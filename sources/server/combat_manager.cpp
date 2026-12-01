#include "combat_manager.h"
#include "game.h"
#include "forced_logout.h"
#include "owner_type.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include "refusal_log.h"
#include "status_effect_manager.h"
#include "war_manager.h"
#include "skill_manager.h"
#include "magic_manager.h"
#include "item_manager.h"
#include "item.h"
#include "item/magic_gem.h"
#include "entity_manager.h"
#include "loot_manager.h"
#include "delay_event_manager.h"
#include "dynamic_object_manager.h"
#include "packet/shared_packets.h"
#include "shared_calculations.h"
#include "balance_constants.h"
#include "game/action/action_timing.h"
#include "game/action/attack_reach.h"
#include "game/action/cast_range.h"
#include "action/action_pipeline.h"
#include "action/health.h"
#include "action/reactions.h"
#include "log.h"
#include "server_log_channels.h"
#include "random_util.h"
#include "entity_stream.h"
#include "player_stats.h"
#include "player_progression.h"

using namespace hb::shared::net;

using hb::log_channel;
using namespace hb::shared::action;
using namespace hb::server::net;
using namespace hb::server::config;
using hb::shared::item::to_int;
using namespace hb::shared::item;
using namespace hb::shared::direction;
namespace sock = hb::shared::net::socket;
namespace dynamic_object = hb::shared::dynamic_object;
namespace smap = hb::server::map;
namespace sdelay = hb::server::delay_event;
using namespace hb::server::npc;
namespace health = hb::server::action::health;
namespace hp_cause = hb::server::action::hp_cause;

static constexpr char _tmp_cTmpDirX[9] = { 0,0,1,1,1,0,-1,-1,-1 };
static constexpr char _tmp_cTmpDirY[9] = { 0,-1,-1,0,1,1,1,0,-1 };

static int ___iCAB5[] = { 0,0, 0,1,2 };
static int ___iCAB6[] = { 0,0, 0,0,0 };
static int ___iCAB7[] = { 0,0, 1,2,3 };
static int ___iCAB8[] = { 0,0, 1,3,5 };
static int ___iCAB9[] = { 0,0, 2,4,8 };
static int ___iCAB10[] = { 0,0, 1,2,3 };

void CombatManager::remove_from_target(short target_h, char target_type, int code)
{
	
	uint32_t time = GameClock::GetTimeMS();

	for(int i = 0; i < MaxNpcs; i++)
		if (m_game->m_npc_list[i] != 0) {
			if ((m_game->m_npc_list[i]->m_target_index == target_h) &&
				(m_game->m_npc_list[i]->m_target_type == target_type)) {

				switch (code) {
				case hb::shared::magic::Invisibility:
					if (m_game->m_npc_list[i]->m_special_ability == 1) {
					}
					else {
						m_game->m_npc_list[i]->m_behavior = Behavior::Move;
						m_game->m_npc_list[i]->m_target_index = 0;
						m_game->m_npc_list[i]->m_target_type = 0;
					}
					break;

				default:
					m_game->m_npc_list[i]->m_behavior = Behavior::Move;
					m_game->m_npc_list[i]->m_target_index = 0;
					m_game->m_npc_list[i]->m_target_type = 0;
					break;
				}
			}
		}
}

int CombatManager::get_danger_value(int npc_h, short dX, short dY)
{
	int danger_value;
	short owner, do_type;
	char  owner_type;
	uint32_t register_time;

	if (m_game->m_npc_list[npc_h] == 0) return false;

	danger_value = 0;

	for(int ix = dX - 2; ix <= dX + 2; ix++)
		for(int iy = dY - 2; iy <= dY + 2; iy++) {
			m_game->m_map_list[m_game->m_npc_list[npc_h]->m_map_index]->get_owner(&owner, &owner_type, ix, iy);
			m_game->m_map_list[m_game->m_npc_list[npc_h]->m_map_index]->get_dynamic_object(ix, iy, &do_type, &register_time);

			if (do_type == 1) danger_value++;

			switch (owner_type) {
			case 0:
				break;
			case hb::shared::owner_class::Player:
				if (m_game->m_client_list[owner] == 0) break;
				if (m_game->m_npc_list[npc_h]->m_side != m_game->m_client_list[owner]->m_side)
					danger_value++;
				else danger_value--;
				break;
			case hb::shared::owner_class::Npc:
				if (m_game->m_npc_list[owner] == 0) break;
				if (m_game->m_npc_list[npc_h]->m_side != m_game->m_npc_list[owner]->m_side)
					danger_value++;
				else danger_value--;
				break;
			}
		}

	return danger_value;
}

void CombatManager::client_killed_handler(int client_h, int attacker_h, char attacker_type, short damage)
{
	char attacker_name[hb::shared::limits::NpcNameLen];
	short attacker_weapon;
	int ex_h;
	bool  is_s_aattacked = false;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;
	if (m_game->m_client_list[client_h]->m_is_killed) return;
	if (hb::server::forced_logout::is_untouchable(*m_game, *m_game->m_client_list[client_h])) return;

	m_game->m_client_list[client_h]->m_is_killed = true;
	m_game->m_client_list[client_h]->m_is_being_resurrected = false;
	health::set(*m_game, health::player(client_h), 0, hp_cause::death);
	{
		// Fields and traps pass the victim as its own attacker: report those as killed by the environment.
		const bool self = attacker_type == hb::shared::owner_class::Player && attacker_h == client_h;
		const hb::server::action::entity_ref killer = self ? hb::server::action::entity_ref{}
			: hb::server::action::entity_ref{attacker_h, attacker_type};
		hb::server::action::reactions().on_killed.emit({*m_game, health::player(client_h), killer, damage});
	}
	if (m_game->m_client_list[client_h] == nullptr) return;

	for(int i = 0; i < hb::server::config::MaxMagicEffects; i++)
		m_game->m_client_list[client_h]->m_magic_effect_status[i] = 0;

	m_game->m_status_effect_manager->set_defense_shield_flag(client_h, hb::shared::owner_class::Player, false);
	m_game->m_status_effect_manager->set_magic_protection_flag(client_h, hb::shared::owner_class::Player, false);
	m_game->m_status_effect_manager->set_protection_from_arrow_flag(client_h, hb::shared::owner_class::Player, false);
	m_game->m_status_effect_manager->set_illusion_movement_flag(client_h, hb::shared::owner_class::Player, false);
	m_game->m_status_effect_manager->set_illusion_flag(client_h, hb::shared::owner_class::Player, false);
	m_game->m_status_effect_manager->set_inhibition_casting_flag(client_h, hb::shared::owner_class::Player, false);
	m_game->m_status_effect_manager->set_poison_flag(client_h, hb::shared::owner_class::Player, false);
	m_game->m_client_list[client_h]->m_is_poisoned = false;
	m_game->m_client_list[client_h]->m_poison_level = 0;
	m_game->send_notify_msg(0, client_h, Notify::MagicEffectOff, hb::shared::magic::Poison, 0, 0, 0);
	m_game->m_status_effect_manager->set_ice_flag(client_h, hb::shared::owner_class::Player, false);
	m_game->m_status_effect_manager->set_berserk_flag(client_h, hb::shared::owner_class::Player, false);
	m_game->m_status_effect_manager->set_invisibility_flag(client_h, hb::shared::owner_class::Player, false);
	m_game->m_item_manager->set_slate_flag(client_h, SlateClearNotify, false);

	if (m_game->m_client_list[client_h]->m_is_exchange_mode) {
		ex_h = m_game->m_client_list[client_h]->m_exchange_h;
		m_game->m_item_manager->clear_exchange_status(ex_h);
		m_game->m_item_manager->clear_exchange_status(client_h);
	}

	remove_from_target(client_h, hb::shared::owner_class::Player);

	for (int i = 0; i < MaxNpcs; i++)
		if (m_game->m_npc_list[i] != 0) {
			if ((m_game->m_npc_list[i]->m_is_summoned) &&
				(m_game->m_npc_list[i]->m_follow_owner_index == client_h) &&
				(m_game->m_npc_list[i]->m_follow_owner_type == hb::shared::owner_class::Player)) {
				m_game->m_entity_manager->delete_entity(i);
			}
		}

	std::memset(attacker_name, 0, sizeof(attacker_name));
	switch (attacker_type) {
	case hb::shared::owner_class::PlayerIndirect:
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[attacker_h] != 0)
			memcpy(attacker_name, m_game->m_client_list[attacker_h]->m_char_name, hb::shared::limits::CharNameLen - 1);
		break;
	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[attacker_h] != 0)
#ifdef DEF_LOCALNPCNAME
			std::snprintf(attacker_name, sizeof(attacker_name), "NPCNPCNPC@%d", m_game->m_npc_list[attacker_h]->m_type);
#else 
			memcpy(attacker_name, m_game->m_npc_list[attacker_h]->m_npc_name, hb::shared::limits::NpcNameLen - 1);
#endif
		break;
	default:
		break;
	}

	m_game->send_notify_msg(0, client_h, Notify::Killed, 0, 0, 0, attacker_name);
	if (attacker_type == hb::shared::owner_class::Player) {
		attacker_weapon = to_int(m_game->m_client_list[attacker_h]->get_equipped_weapon_class());
	}
	else attacker_weapon = 1;
	hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, client_h, hb::shared::owner_class::Player, Type::Dying, damage, attacker_weapon, 0);
	m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->clear_owner(12, client_h, hb::shared::owner_class::Player, m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y);
	m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_dead_owner(client_h, hb::shared::owner_class::Player, m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y);
	if (m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_type == smap::MapType::NoPenaltyNoReward) return;
	if (m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_is_heldenian_map) {
		if (m_game->m_client_list[client_h]->m_side == 1) {
			m_game->m_heldenian_aresden_dead++;
		}
		else if (m_game->m_client_list[client_h]->m_side == 2) {
			m_game->m_heldenian_elvine_dead++;
		}
		m_game->m_war_manager->update_heldenian_status();
		hb::server::war::credit_summon_kill(*m_game, attacker_h, attacker_type, m_game->m_client_list[client_h]->m_map_index, m_game->m_client_list[client_h]->m_level);
	}

	if (attacker_type == hb::shared::owner_class::Player) {
		switch (m_game->m_client_list[attacker_h]->m_special_ability_type) {
		case 1:
		case 2:
		case 3:
		case 4:
		case 5:
			is_s_aattacked = true;
			break;
		}

		if (attacker_h == client_h) return;
		if (memcmp(m_game->m_client_list[client_h]->m_location, "NONE", 4) == 0) {
			if (m_game->m_client_list[client_h]->m_player_kill_count == 0) {

				m_game->m_loot_manager->apply_pk_penalty(attacker_h, client_h);
			}
			else {

				m_game->m_loot_manager->pk_kill_reward_handler(attacker_h, client_h);
			}
		}
		else {
			if (memcmp(m_game->m_client_list[attacker_h]->m_location, "NONE", 4) == 0) {
				if (m_game->m_client_list[client_h]->m_player_kill_count == 0) {
					m_game->m_loot_manager->apply_pk_penalty(attacker_h, client_h);
				}
				else {

				}
			}
			else {
				if (memcmp(m_game->m_client_list[client_h]->m_location, m_game->m_client_list[attacker_h]->m_location, 10) == 0) {
					if (m_game->m_client_list[client_h]->m_player_kill_count == 0) {
						m_game->m_loot_manager->apply_pk_penalty(attacker_h, client_h);
					}
					else {
						m_game->m_loot_manager->pk_kill_reward_handler(attacker_h, client_h);
					}
				}
				else {
					m_game->m_loot_manager->enemy_kill_reward_handler(attacker_h, client_h);
				}
			}
		}

		if (m_game->m_client_list[client_h]->m_player_kill_count == 0) {
			if (memcmp(m_game->m_client_list[attacker_h]->m_location, "NONE", 4) == 0) {
			}
			else {
				if (memcmp(m_game->m_client_list[attacker_h]->m_location, m_game->m_client_list[client_h]->m_location, 10) == 0) {
				}
				else {
					m_game->m_loot_manager->apply_combat_killed_penalty(client_h, 2, is_s_aattacked);
				}
			}
		}
		else if ((m_game->m_client_list[client_h]->m_player_kill_count >= 1) && (m_game->m_client_list[client_h]->m_player_kill_count <= 3)) {
			m_game->m_loot_manager->apply_combat_killed_penalty(client_h, 3, is_s_aattacked);
		}
		else if ((m_game->m_client_list[client_h]->m_player_kill_count >= 4) && (m_game->m_client_list[client_h]->m_player_kill_count <= 11)) {
			m_game->m_loot_manager->apply_combat_killed_penalty(client_h, 6, is_s_aattacked);
		}
		else if ((m_game->m_client_list[client_h]->m_player_kill_count >= 12)) {
			m_game->m_loot_manager->apply_combat_killed_penalty(client_h, 12, is_s_aattacked);
		}
		char txt[128];
		std::memset(txt, 0, sizeof(txt));
		std::snprintf(txt, sizeof(txt), "%s killed %s", m_game->m_client_list[attacker_h]->m_char_name, m_game->m_client_list[client_h]->m_char_name);
		for(int killedi = 0; killedi < MaxClients; killedi++) {
			if (m_game->m_client_list[killedi] != 0 && killedi != attacker_h) {
				m_game->send_notify_msg(0, killedi, Notify::NoticeMsg, 0, 0, 0, txt);
			}
		}
		std::memset(txt, 0, sizeof(txt));
		hb::logger::log<log_channel::pvp>("{}({}) killed {}({}) in {}({},{})", m_game->m_client_list[attacker_h]->m_char_name, m_game->m_client_list[attacker_h]->m_ip_address, m_game->m_client_list[client_h]->m_char_name, m_game->m_client_list[client_h]->m_ip_address, m_game->m_client_list[client_h]->m_map_name, m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y);
	}
	else if (attacker_type == hb::shared::owner_class::Npc) {

		pk_log(PkLog::ByNpc, client_h, 0, attacker_name);

		if (m_game->m_client_list[client_h]->m_player_kill_count == 0) {
			m_game->m_loot_manager->apply_combat_killed_penalty(client_h, 1, is_s_aattacked);
		}
		else if ((m_game->m_client_list[client_h]->m_player_kill_count >= 1) && (m_game->m_client_list[client_h]->m_player_kill_count <= 3)) {
			m_game->m_loot_manager->apply_combat_killed_penalty(client_h, 3, is_s_aattacked);
		}
		else if ((m_game->m_client_list[client_h]->m_player_kill_count >= 4) && (m_game->m_client_list[client_h]->m_player_kill_count <= 11)) {
			m_game->m_loot_manager->apply_combat_killed_penalty(client_h, 6, is_s_aattacked);
		}
		else if ((m_game->m_client_list[client_h]->m_player_kill_count >= 12)) {
			m_game->m_loot_manager->apply_combat_killed_penalty(client_h, 12, is_s_aattacked);
		}
		char txt[128];
		std::memset(txt, 0, sizeof(txt));
		std::snprintf(txt, sizeof(txt), "%s killed %s", m_game->m_npc_list[attacker_h]->m_npc_name, m_game->m_client_list[client_h]->m_char_name);
		for(int Killedi = 0; Killedi < MaxClients; Killedi++) {
			if (m_game->m_client_list[Killedi] != 0) {
				m_game->send_notify_msg(0, Killedi, Notify::NoticeMsg, 0, 0, 0, txt);
			}
		}
	}
	else if (attacker_type == hb::shared::owner_class::PlayerIndirect) {
		pk_log(PkLog::ByOther, client_h, 0, 0);

	}
}

/// <summary>The damage of a player's spell with the bonus of a Berserk wand in hand (861 or 862): 25% on every spell (d-118). Any other weapon leaves it unchanged.</summary>
/// <tags>spell, damage, berserk wand</tags>
static int add_berserk_wand_damage(const CClient& caster, int damage)
{
	const int slot = caster.m_item_equipment_status[to_int(EquipPos::RightHand)];
	if (slot == -1 || caster.m_item_list[slot] == nullptr) return damage;

	const short weapon_id = caster.m_item_list[slot]->m_id_num;
	if (weapon_id != ItemId::BerserkWandMS20 && weapon_id != ItemId::BerserkWandMS10) return damage;
	return damage + damage / 4;
}

void CombatManager::effect_damage_spot(short attacker_h, char attacker_type, short target_h, char target_type, short v1, short v2, short v3, bool exp, int attr)
{
	int party_id, damage, side_condition, index, remain_life, temp, max_super_attack, rep_damage;
	char attacker_side;
	direction damage_move_dir;
	uint32_t time, exp_gained;
	double tmp1, tmp2, tmp3;
	short atk_x, atk_y, tgt_x, tgt_y, dX, dY, item_index;

	if (attacker_type == hb::shared::owner_class::Player)
		if (m_game->m_client_list[attacker_h] == 0) return;

	if (attacker_type == hb::shared::owner_class::Npc)
		if (m_game->m_npc_list[attacker_h] == 0) return;

	time = GameClock::GetTimeMS();
	damage = hb::server::random_util::dice(v1, v2) + v3;
	if (damage <= 0) damage = 0;

	switch (attacker_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[attacker_h]->m_hero_armour_bonus == 2) damage += 4;
		damage = add_berserk_wand_damage(*m_game->m_client_list[attacker_h], damage);
		if ((m_game->m_client_list[attacker_h]->m_item_equipment_status[to_int(EquipPos::LeftHand)] == -1) || (m_game->m_client_list[attacker_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)] == -1)) {
			item_index = m_game->m_client_list[attacker_h]->m_item_equipment_status[to_int(EquipPos::RightHand)];
			if ((item_index != -1) && (m_game->m_client_list[attacker_h]->m_item_list[item_index] != 0)) {
				if (m_game->m_client_list[attacker_h]->m_item_list[item_index]->m_id_num == 732 || m_game->m_client_list[attacker_h]->m_item_list[item_index]->m_id_num == 738) {
					damage = damage * 12 / 10;
				}
				if (m_game->m_client_list[attacker_h]->m_item_list[item_index]->m_id_num == 863 || m_game->m_client_list[attacker_h]->m_item_list[item_index]->m_id_num == 864) {
					if (m_game->m_client_list[attacker_h]->m_rating > 0) {
						rep_damage = m_game->m_client_list[attacker_h]->m_rating / 100;
						if (rep_damage < 5) rep_damage = 5;
						if (rep_damage > 15) rep_damage = 15;
						damage += rep_damage;
					}
					if (target_type == hb::shared::owner_class::Player) {
						if (m_game->m_client_list[target_h] != 0) {
							if (m_game->m_client_list[target_h]->m_rating < 0) {
								rep_damage = (abs(m_game->m_client_list[target_h]->m_rating) / 10);
								if (rep_damage > 10) rep_damage = 10;
								damage += rep_damage;
							}
						}
					}
				}
			}
			item_index = m_game->m_client_list[attacker_h]->m_item_equipment_status[to_int(EquipPos::Neck)];
			if ((item_index != -1) && (m_game->m_client_list[attacker_h]->m_item_list[item_index] != 0)) {
				if (m_game->m_client_list[attacker_h]->m_item_list[item_index]->m_id_num == 859) { // NecklaceOfKloness  
					if (target_type == hb::shared::owner_class::Player) {
						if (m_game->m_client_list[target_h] != 0) {
							rep_damage = (abs(m_game->m_client_list[target_h]->m_rating) / 20);
							if (rep_damage > 5) rep_damage = 5;
							damage += rep_damage;
						}
					}
				}
			}
		}

		if ((m_game->m_is_crusade_mode == false) && (m_game->m_client_list[attacker_h]->m_is_player_civil) && (target_type == hb::shared::owner_class::Player)) return;

		tmp1 = (double)damage;
		tmp2 = (double)(m_game->m_client_list[attacker_h]->m_mag + m_game->m_client_list[attacker_h]->m_angelic_mag);
		tmp2 = tmp2 / 3.3f;
		tmp3 = tmp1 + (tmp1 * (tmp2 / 100.0f));
		damage = (int)(tmp3 + 0.5f);

		damage += m_game->m_client_list[attacker_h]->m_add_magical_damage;
		if (damage <= 0) damage = 0;

		if (m_game->m_map_list[m_game->m_client_list[attacker_h]->m_map_index]->m_is_fight_zone)
			damage += damage / 3;

		if (m_game->m_war_manager->check_heldenian_map(attacker_h, m_game->m_bt_field_map_index, hb::shared::owner_class::Player) == 1) {
			damage += damage / 3;
		}

		if ((target_type == hb::shared::owner_class::Player) && (m_game->m_is_crusade_mode) && (m_game->m_client_list[attacker_h]->m_crusade_duty == 1)) {
			if (m_game->m_client_list[attacker_h]->m_level <= 80) {
				damage += (damage * 7) / 10;
			}
			else if (m_game->m_client_list[attacker_h]->m_level <= 100) {
				damage += damage / 2;
			}
			else
				damage += damage / 3;
		}

		attacker_side = m_game->m_client_list[attacker_h]->m_side;
		atk_x = m_game->m_client_list[attacker_h]->m_x;
		atk_y = m_game->m_client_list[attacker_h]->m_y;
		party_id = m_game->m_client_list[attacker_h]->m_party_id;
		break;

	case hb::shared::owner_class::Npc:
		attacker_side = m_game->m_npc_list[attacker_h]->m_side;
		atk_x = m_game->m_npc_list[attacker_h]->m_x;
		atk_y = m_game->m_npc_list[attacker_h]->m_y;
		break;
	}

	switch (target_type) {
	case hb::shared::owner_class::Player:

		if (m_game->m_client_list[target_h] == 0) return;
		if (m_game->m_client_list[target_h]->m_is_init_complete == false) return;
		if (m_game->m_client_list[target_h]->m_is_killed) return;
		if (hb::server::forced_logout::is_untouchable(*m_game, target_h, target_type)) return;

		if (m_game->m_client_list[target_h]->m_is_gm_mode)
		{
			uint32_t now = GameClock::GetTimeMS();
			if (now - m_game->m_client_list[target_h]->m_last_gm_immune_notify_time > 2000)
			{
				m_game->m_client_list[target_h]->m_last_gm_immune_notify_time = now;
				hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, target_h, hb::shared::owner_class::Player, Type::Damage, Sentinel::DamageImmune, 0, 0);
			}
			return;
		}

		if (m_game->m_client_list[target_h]->m_status.slate_invincible) return;

		if ((attacker_type == hb::shared::owner_class::Player) && (m_game->m_is_crusade_mode == false) &&
			(m_game->m_client_list[target_h]->m_player_kill_count == 0) && (m_game->m_client_list[target_h]->m_is_player_civil)) return;

		if ((attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[target_h]->m_is_neutral) &&
			(m_game->m_client_list[target_h]->m_player_kill_count == 0) && (m_game->m_client_list[target_h]->m_is_own_location)) return;

		if ((time - m_game->m_client_list[target_h]->m_time) > (uint32_t)m_game->m_lag_protection_interval) return;
		if ((m_game->m_map_list[m_game->m_client_list[target_h]->m_map_index]->m_is_attack_enabled == false)) return;
		if ((attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[attacker_h]->m_is_neutral) && (m_game->m_client_list[target_h]->m_player_kill_count == 0)) return;
		if ((m_game->m_client_list[target_h]->m_party_id != 0) && (party_id == m_game->m_client_list[target_h]->m_party_id)) return;

		if (attacker_type == hb::shared::owner_class::Player) {
			if (m_game->m_client_list[attacker_h]->m_is_safe_attack_mode) {
				if (attacker_h == target_h) return;
				side_condition = get_player_relationship_raw(attacker_h, target_h);
				if ((side_condition == 7) || (side_condition == 2) || (side_condition == 6)) {

				}
				else {
					if (m_game->m_map_list[m_game->m_client_list[attacker_h]->m_map_index]->m_is_fight_zone) {

					}
					else return;
				}
			}

			if (m_game->m_map_list[m_game->m_client_list[target_h]->m_map_index]->get_attribute(m_game->m_client_list[target_h]->m_x, m_game->m_client_list[target_h]->m_y, 0x00000005) != 0) return;
		}

		m_game->m_skill_manager->clear_skill_using_status(target_h);

		switch (attr) {
		case 1:
			if (m_game->m_client_list[target_h]->m_add_abs_earth != 0) {
				tmp1 = (double)damage;
				tmp2 = (double)m_game->m_client_list[target_h]->m_add_abs_earth;
				tmp3 = (tmp2 / 100.0f) * tmp1;
				damage = damage - (int)(tmp3);
				if (damage < 0) damage = 0;
			}
			break;

		case 2:
			if (m_game->m_client_list[target_h]->m_add_abs_air != 0) {
				tmp1 = (double)damage;
				tmp2 = (double)m_game->m_client_list[target_h]->m_add_abs_air;
				tmp3 = (tmp2 / 100.0f) * tmp1;
				damage = damage - (int)(tmp3);
				if (damage < 0) damage = 0;
			}
			break;

		case 3:
			if (m_game->m_client_list[target_h]->m_add_abs_fire != 0) {
				tmp1 = (double)damage;
				tmp2 = (double)m_game->m_client_list[target_h]->m_add_abs_fire;
				tmp3 = (tmp2 / 100.0f) * tmp1;
				damage = damage - (int)(tmp3);
				if (damage < 0) damage = 0;
			}
			break;

		case 4:
			if (m_game->m_client_list[target_h]->m_add_abs_water != 0) {
				tmp1 = (double)damage;
				tmp2 = (double)m_game->m_client_list[target_h]->m_add_abs_water;
				tmp3 = (tmp2 / 100.0f) * tmp1;
				damage = damage - (int)(tmp3);
				if (damage < 0) damage = 0;
			}
			break;

		default: break;
		}

		index = m_game->m_client_list[target_h]->m_magic_damage_save_item_index;
		if ((index != -1) && (index >= 0) && (index < hb::shared::limits::MaxItems)) {

			switch (m_game->m_client_list[target_h]->m_item_list[index]->m_id_num) {
			case 335:
				tmp1 = (double)damage;
				tmp2 = tmp1 * 0.2f;
				tmp3 = tmp1 - tmp2;
				damage = (int)(tmp3 + 0.5f);
				break;

			case 337:
				tmp1 = (double)damage;
				tmp2 = tmp1 * 0.1f;
				tmp3 = tmp1 - tmp2;
				damage = (int)(tmp3 + 0.5f);
				break;
			}
			if (damage <= 0) damage = 0;

			remain_life = m_game->m_client_list[target_h]->m_item_list[index]->m_instance.cur_durability;
			if (remain_life <= damage) {
				m_game->m_item_manager->item_deplete_handler(target_h, index, true);
			}
			else {
				m_game->m_client_list[target_h]->m_item_list[index]->m_instance.cur_durability -= damage;
				m_game->send_notify_msg(0, target_h, Notify::CurDurability, index, m_game->m_client_list[target_h]->m_item_list[index]->m_instance.cur_durability, 0, 0);
			}
		}

		if (m_game->m_client_list[target_h]->m_add_abs_magical_defense != 0) {
			tmp1 = (double)damage;
			tmp2 = (double)m_game->m_client_list[target_h]->m_add_abs_magical_defense;
			tmp3 = (tmp2 / 100.0f) * tmp1;
			damage = damage - (int)tmp3;
		}

		if (target_type == hb::shared::owner_class::Player) {
			damage -= (hb::server::random_util::dice(1, m_game->m_client_list[target_h]->m_vit / 10) - 1);
			if (damage <= 0) damage = 0;
		}

		if ((m_game->m_client_list[target_h]->m_is_lucky_effect) &&
			(hb::server::random_util::dice(1, 10) == 5) && (m_game->m_client_list[target_h]->m_hp <= damage)) {
			damage = m_game->m_client_list[target_h]->m_hp - 1;
		}

		if (m_game->m_client_list[target_h]->m_magic_effect_status[hb::shared::magic::Protect] == 2)
			damage = damage / 2;

		if ((attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[target_h]->m_is_special_ability_enabled)) {
			switch (m_game->m_client_list[target_h]->m_special_ability_type) {
			case 51:
			case 52:
				return;
			}
		}

		// The damage listeners stamp the damage time and interrupt a cast (reactions.cpp).
		health::apply_delta(*m_game, health::player(target_h), -damage, {attacker_h, attacker_type}, hp_cause::spell);
		if (m_game->m_client_list[target_h]->m_hp <= 0) {
			client_killed_handler(target_h, attacker_h, attacker_type, damage);
		}
		else {
			if (damage > 0) {
				if (m_game->m_client_list[target_h]->m_add_trans_mana > 0) {
					tmp1 = (double)m_game->m_client_list[target_h]->m_add_trans_mana;
					tmp2 = (double)damage;
					tmp3 = (tmp1 / 100.0f) * tmp2 + 1.0f;

					temp = hb::server::player_stats::get_max_mp(*m_game, target_h);
					m_game->m_client_list[target_h]->m_mp += (int)tmp3;
					if (m_game->m_client_list[target_h]->m_mp > temp) m_game->m_client_list[target_h]->m_mp = temp;
				}

				if (m_game->m_client_list[target_h]->m_add_charge_critical > 0) {
					if (hb::server::random_util::dice(1, 100) <= static_cast<uint32_t>(m_game->m_client_list[target_h]->m_add_charge_critical)) {
						max_super_attack = (m_game->m_client_list[target_h]->m_level / 10);
						if (m_game->m_client_list[target_h]->m_super_attack_left < max_super_attack) m_game->m_client_list[target_h]->m_super_attack_left++;
						m_game->send_notify_msg(0, target_h, Notify::SuperAttackLeft, 0, 0, 0, 0);
					}
				}

				m_game->send_notify_msg(0, target_h, Notify::Hp, 0, 0, 0, 0);
				hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, target_h, hb::shared::owner_class::Player, Type::Damage, damage, 0, 0);

				if (m_game->m_client_list[target_h]->m_skill_using_status[19] != true) {
					m_game->m_map_list[m_game->m_client_list[target_h]->m_map_index]->clear_owner(0, target_h, hb::shared::owner_class::Player, m_game->m_client_list[target_h]->m_x, m_game->m_client_list[target_h]->m_y);
					m_game->m_map_list[m_game->m_client_list[target_h]->m_map_index]->set_owner(target_h, hb::shared::owner_class::Player, m_game->m_client_list[target_h]->m_x, m_game->m_client_list[target_h]->m_y);
				}

				if (m_game->m_client_list[target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] != 0) {
					m_game->send_notify_msg(0, target_h, Notify::MagicEffectOff, hb::shared::magic::HoldObject, m_game->m_client_list[target_h]->m_magic_effect_status[hb::shared::magic::HoldObject], 0, 0);
					m_game->m_client_list[target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] = 0;
					m_game->m_delay_event_manager->remove_from_delay_event_list(target_h, hb::shared::owner_class::Player, hb::shared::magic::HoldObject);
				}
			}
		}

		tgt_x = m_game->m_client_list[target_h]->m_x;
		tgt_y = m_game->m_client_list[target_h]->m_y;
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[target_h] == 0) return;
		if (m_game->m_npc_list[target_h]->m_hp <= 0) return;
		if ((m_game->m_is_crusade_mode) && (attacker_side == m_game->m_npc_list[target_h]->m_side)) return;

		tgt_x = m_game->m_npc_list[target_h]->m_x;
		tgt_y = m_game->m_npc_list[target_h]->m_y;

		switch (m_game->m_npc_list[target_h]->m_action_limit) {
		case 1:
		case 2:
			return;

		case 4:
			if (tgt_x == atk_x) {
				if (tgt_y == atk_y) return;
				else if (tgt_y > atk_y) damage_move_dir = direction::south;
				else if (tgt_y < atk_y) damage_move_dir = direction::north;
			}
			else if (tgt_x > atk_x) {
				if (tgt_y == atk_y)     damage_move_dir = direction::east;
				else if (tgt_y > atk_y) damage_move_dir = direction::southeast;
				else if (tgt_y < atk_y) damage_move_dir = direction::northeast;
			}
			else if (tgt_x < atk_x) {
				if (tgt_y == atk_y)     damage_move_dir = direction::west;
				else if (tgt_y > atk_y) damage_move_dir = direction::southwest;
				else if (tgt_y < atk_y) damage_move_dir = direction::northwest;
			}

			dX = m_game->m_npc_list[target_h]->m_x + _tmp_cTmpDirX[damage_move_dir];
			dY = m_game->m_npc_list[target_h]->m_y + _tmp_cTmpDirY[damage_move_dir];

			if (m_game->m_map_list[m_game->m_npc_list[target_h]->m_map_index]->get_moveable(dX, dY, 0) == false) {
				damage_move_dir = static_cast<direction>(hb::server::random_util::dice(1, 8));
				dX = m_game->m_npc_list[target_h]->m_x + _tmp_cTmpDirX[damage_move_dir];
				dY = m_game->m_npc_list[target_h]->m_y + _tmp_cTmpDirY[damage_move_dir];
				if (m_game->m_map_list[m_game->m_npc_list[target_h]->m_map_index]->get_moveable(dX, dY, 0) == false) return;
			}

			hb::server::action::npc_knockback(*m_game, target_h, damage_move_dir);

			dX = m_game->m_npc_list[target_h]->m_x + _tmp_cTmpDirX[damage_move_dir];
			dY = m_game->m_npc_list[target_h]->m_y + _tmp_cTmpDirY[damage_move_dir];

			if (m_game->m_map_list[m_game->m_npc_list[target_h]->m_map_index]->get_moveable(dX, dY, 0) == false) {
				damage_move_dir = static_cast<direction>(hb::server::random_util::dice(1, 8));
				dX = m_game->m_npc_list[target_h]->m_x + _tmp_cTmpDirX[damage_move_dir];
				dY = m_game->m_npc_list[target_h]->m_y + _tmp_cTmpDirY[damage_move_dir];

				if (m_game->m_map_list[m_game->m_npc_list[target_h]->m_map_index]->get_moveable(dX, dY, 0) == false) return;
			}

			hb::server::action::npc_knockback(*m_game, target_h, damage_move_dir);

			if (m_game->m_war_manager->check_energy_sphere_destination(target_h, attacker_h, attacker_type)) {
				if (m_game->m_entity_manager != NULL)
					m_game->m_entity_manager->delete_entity(target_h);
			}
			return;
		}

		if (attacker_type == hb::shared::owner_class::Player) {
			switch (m_game->m_npc_list[target_h]->m_type) {
			case 40:
			case 41:
				if ((m_game->m_client_list[attacker_h]->m_side == 0) || (m_game->m_npc_list[target_h]->m_side == m_game->m_client_list[attacker_h]->m_side)) return;
				break;
			}
		}

		switch (m_game->m_npc_list[target_h]->m_type) {
		case 67: // McGaffin
		case 68: // Perry
		case 69: // Devlin
			return;
		}

		if (m_game->m_npc_list[target_h]->m_abs_damage > 0) {
			tmp1 = (double)damage;
			tmp2 = (double)(m_game->m_npc_list[target_h]->m_abs_damage) / 100.0f;
			tmp3 = tmp1 * tmp2;
			tmp2 = tmp1 - tmp3;
			damage = (int)tmp2;
			if (damage < 0) damage = 1;
		}

		if (m_game->m_npc_list[target_h]->m_magic_effect_status[hb::shared::magic::Protect] == 2)
			damage = damage / 2;

		health::apply_delta(*m_game, health::npc(target_h), -damage, {attacker_h, attacker_type}, hp_cause::spell);
		if (m_game->m_npc_list[target_h]->m_hp < 0) {
			if (m_game->m_entity_manager != NULL)
				m_game->m_entity_manager->on_entity_killed(target_h, attacker_h, attacker_type, damage);
		}
		else {
			switch (attacker_type) {
			case hb::shared::owner_class::Player:
				if ((m_game->m_npc_list[target_h]->m_type != 21) && (m_game->m_npc_list[target_h]->m_type != 55) && (m_game->m_npc_list[target_h]->m_type != 56)
					&& (m_game->m_npc_list[target_h]->m_side == attacker_side)) return;
				break;

			case hb::shared::owner_class::Npc:
				if (m_game->m_npc_list[attacker_h]->m_side == m_game->m_npc_list[target_h]->m_side) return;
				break;
			}

			hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, target_h, hb::shared::owner_class::Npc, Type::Damage, damage, 0, 0);

			if ((hb::server::random_util::dice(1, 3) == 2) && (m_game->m_npc_list[target_h]->m_action_limit == 0)) {
				if ((attacker_type == hb::shared::owner_class::Npc) &&
					(m_game->m_npc_list[attacker_h]->m_type == m_game->m_npc_list[target_h]->m_type) &&
					(m_game->m_npc_list[attacker_h]->m_side == m_game->m_npc_list[target_h]->m_side)) return;

				m_game->m_npc_list[target_h]->m_behavior = Behavior::Attack;
				m_game->m_npc_list[target_h]->m_behavior_turn_count = 0;
				m_game->m_npc_list[target_h]->m_target_index = attacker_h;
				m_game->m_npc_list[target_h]->m_target_type = attacker_type;

				m_game->m_npc_list[target_h]->m_time = time;

				if (m_game->m_npc_list[target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] != 0) {
					m_game->m_npc_list[target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] = 0;
					m_game->m_delay_event_manager->remove_from_delay_event_list(target_h, hb::shared::owner_class::Npc, hb::shared::magic::HoldObject);
				}

				if ((m_game->m_npc_list[target_h]->m_no_die_remain_exp > 0) && (m_game->m_npc_list[target_h]->m_is_summoned != true) &&
					(attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[attacker_h] != 0)) {
					if (m_game->m_npc_list[target_h]->m_no_die_remain_exp > static_cast<uint32_t>(damage)) {
						exp_gained = damage;
						if ((m_game->m_is_crusade_mode) && (exp_gained > 10)) exp_gained = 10;

						if (m_game->m_client_list[attacker_h]->m_add_exp > 0) {
							tmp1 = (double)m_game->m_client_list[attacker_h]->m_add_exp;
							tmp2 = (double)exp_gained;
							tmp3 = (tmp1 / 100.0f) * tmp2;
							exp_gained += (uint32_t)tmp3;
						}

						if (m_game->m_client_list[attacker_h]->m_level > 100) {
							switch (m_game->m_npc_list[target_h]->m_type) {
							case 55:
							case 56:
								exp_gained = 0;
								break;
							default: break;
							}
						}

						if (exp_gained)
							hb::server::player_progression::get_exp(*m_game, attacker_h, exp_gained, true);
						else hb::server::player_progression::get_exp(*m_game, attacker_h, (exp_gained / 2), true);
						m_game->m_npc_list[target_h]->m_no_die_remain_exp -= damage;
					}
					else {
						exp_gained = m_game->m_npc_list[target_h]->m_no_die_remain_exp;
						if ((m_game->m_is_crusade_mode) && (exp_gained > 10)) exp_gained = 10;

						if (m_game->m_client_list[attacker_h]->m_add_exp > 0) {
							tmp1 = (double)m_game->m_client_list[attacker_h]->m_add_exp;
							tmp2 = (double)exp_gained;
							tmp3 = (tmp1 / 100.0f) * tmp2;
							exp_gained += (uint32_t)tmp3;
						}

						if (m_game->m_client_list[attacker_h]->m_level > 100) {
							switch (m_game->m_npc_list[target_h]->m_type) {
							case 55:
							case 56:
								exp_gained = 0;
								break;
							default: break;
							}
						}

						if (exp_gained)
							hb::server::player_progression::get_exp(*m_game, attacker_h, exp_gained, true);
						else hb::server::player_progression::get_exp(*m_game, attacker_h, (exp_gained / 2), true);
						m_game->m_npc_list[target_h]->m_no_die_remain_exp = 0;
					}
				}
			}
		}
		break;
	}
}

void CombatManager::effect_damage_spot_damage_move(short attacker_h, char attacker_type, short target_h, char target_type, short atk_x, short atk_y, short v1, short v2, short v3, bool exp, int attr)
{
	int damage, side_condition, index, remain_life, temp, max_super_attack;
	uint32_t time;
	weapon_class::weapon_class wc;
	char attacker_side;
	direction damage_move_dir;
	double tmp1, tmp2, tmp3;
	int party_id, move_damage;
	short tgt_x, tgt_y;

	if (attacker_type == hb::shared::owner_class::Player)
		if (m_game->m_client_list[attacker_h] == 0) return;

	if (attacker_type == hb::shared::owner_class::Npc)
		if (m_game->m_npc_list[attacker_h] == 0) return;

	time = GameClock::GetTimeMS();
	tgt_x = 0;
	tgt_y = 0;

	damage = hb::server::random_util::dice(v1, v2) + v3;
	if (damage <= 0) damage = 0;

	party_id = 0;

	switch (attacker_type) {
	case hb::shared::owner_class::Player:
		damage = add_berserk_wand_damage(*m_game->m_client_list[attacker_h], damage);
		tmp1 = (double)damage;
		tmp2 = (double)(m_game->m_client_list[attacker_h]->m_mag + m_game->m_client_list[attacker_h]->m_angelic_mag);

		tmp2 = tmp2 / 3.3f;
		tmp3 = tmp1 + (tmp1 * (tmp2 / 100.0f));
		damage = (int)(tmp3 + 0.5f);
		if (damage <= 0) damage = 0;

		damage += m_game->m_client_list[attacker_h]->m_add_magical_damage;

		if (m_game->m_map_list[m_game->m_client_list[attacker_h]->m_map_index]->m_is_fight_zone)
			damage += damage / 3;

		if ((target_type == hb::shared::owner_class::Player) && (m_game->m_is_crusade_mode) && (m_game->m_client_list[attacker_h]->m_crusade_duty == 1))
		{
			if (m_game->m_client_list[attacker_h]->m_level <= 80)
			{
				damage += (damage * 7) / 10;
			}
			else if (m_game->m_client_list[attacker_h]->m_level <= 100)
			{
				damage += damage / 2;
			}
			else damage += damage / 3;
		}

		if (m_game->m_client_list[attacker_h]->m_hero_armour_bonus == 2) {
			damage += 4;
		}

		wc = m_game->m_client_list[attacker_h]->get_equipped_weapon_class();
		if (wc == weapon_class::wand) {
			damage += damage / 3;
		}

		if (m_game->m_war_manager->check_heldenian_map(attacker_h, m_game->m_bt_field_map_index, hb::shared::owner_class::Player) == 1) {
			damage += damage / 3;
		}

		attacker_side = m_game->m_client_list[attacker_h]->m_side;

		party_id = m_game->m_client_list[attacker_h]->m_party_id;
		break;

	case hb::shared::owner_class::Npc:
		attacker_side = m_game->m_npc_list[attacker_h]->m_side;
		break;
	}

	switch (target_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[target_h] == 0) return;
		if (m_game->m_client_list[target_h]->m_is_init_complete == false) return;
		if (m_game->m_client_list[target_h]->m_is_killed) return;
		if (hb::server::forced_logout::is_untouchable(*m_game, target_h, target_type)) return;

		if (m_game->m_client_list[target_h]->m_is_gm_mode)
		{
			uint32_t now = GameClock::GetTimeMS();
			if (now - m_game->m_client_list[target_h]->m_last_gm_immune_notify_time > 2000)
			{
				m_game->m_client_list[target_h]->m_last_gm_immune_notify_time = now;
				hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, target_h, hb::shared::owner_class::Player, Type::Damage, Sentinel::DamageImmune, 0, 0);
			}
			return;
		}

		if ((time - m_game->m_client_list[target_h]->m_time) > (uint32_t)m_game->m_lag_protection_interval) return;
		if (m_game->m_client_list[target_h]->m_map_index == -1) return;
		if ((m_game->m_map_list[m_game->m_client_list[target_h]->m_map_index]->m_is_attack_enabled == false)) return;
		if ((attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[attacker_h]->m_is_neutral) && (m_game->m_client_list[target_h]->m_player_kill_count == 0)) return;

		if ((m_game->m_is_crusade_mode == false) && (m_game->m_client_list[target_h]->m_player_kill_count == 0) && (attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[target_h]->m_is_player_civil)) return;
		if ((m_game->m_is_crusade_mode == false) && (m_game->m_client_list[target_h]->m_player_kill_count == 0) && (attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[attacker_h]->m_is_player_civil)) return;

		if ((attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[target_h]->m_is_neutral) && (m_game->m_client_list[target_h]->m_player_kill_count == 0) && (m_game->m_client_list[target_h]->m_is_player_civil)) return;

		if ((m_game->m_client_list[target_h]->m_party_id != 0) && (party_id == m_game->m_client_list[target_h]->m_party_id)) return;

		if (attacker_type == hb::shared::owner_class::Player) {

			if (m_game->m_client_list[attacker_h]->m_is_safe_attack_mode) {
				if (attacker_h == target_h) return;
				side_condition = get_player_relationship_raw(attacker_h, target_h);
				if ((side_condition == 7) || (side_condition == 2) || (side_condition == 6)) {
				}
				else {
					if (m_game->m_map_list[m_game->m_client_list[attacker_h]->m_map_index]->m_is_fight_zone) {
					}
					else return;
				}
			}

			if (m_game->m_map_list[m_game->m_client_list[target_h]->m_map_index]->get_attribute(m_game->m_client_list[target_h]->m_x, m_game->m_client_list[target_h]->m_y, 0x00000005) != 0) return;
		}

		m_game->m_skill_manager->clear_skill_using_status(target_h);

		switch (attr) {
		case 1:
			if (m_game->m_client_list[target_h]->m_add_abs_earth != 0) {
				tmp1 = (double)damage;
				tmp2 = (double)m_game->m_client_list[target_h]->m_add_abs_earth;
				tmp3 = (tmp2 / 100.0f) * tmp1;
				damage = damage - (int)(tmp3);
				if (damage < 0) damage = 0;
			}
			break;

		case 2:
			if (m_game->m_client_list[target_h]->m_add_abs_air != 0) {
				tmp1 = (double)damage;
				tmp2 = (double)m_game->m_client_list[target_h]->m_add_abs_air;
				tmp3 = (tmp2 / 100.0f) * tmp1;
				damage = damage - (int)(tmp3);
				if (damage < 0) damage = 0;
			}
			break;

		case 3:
			if (m_game->m_client_list[target_h]->m_add_abs_fire != 0) {
				tmp1 = (double)damage;
				tmp2 = (double)m_game->m_client_list[target_h]->m_add_abs_fire;
				tmp3 = (tmp2 / 100.0f) * tmp1;
				damage = damage - (int)(tmp3);
				if (damage < 0) damage = 0;
			}
			break;

		case 4:
			if (m_game->m_client_list[target_h]->m_add_abs_water != 0) {
				tmp1 = (double)damage;
				tmp2 = (double)m_game->m_client_list[target_h]->m_add_abs_water;
				tmp3 = (tmp2 / 100.0f) * tmp1;
				damage = damage - (int)(tmp3);
				if (damage < 0) damage = 0;
			}
			break;

		default: break;
		}

		index = m_game->m_client_list[target_h]->m_magic_damage_save_item_index;
		if ((index != -1) && (index >= 0) && (index < hb::shared::limits::MaxItems)) {

			switch (m_game->m_client_list[target_h]->m_item_list[index]->m_id_num) {
			case 335:
				tmp1 = (double)damage;
				tmp2 = tmp1 * 0.2f;
				tmp3 = tmp1 - tmp2;
				damage = (int)(tmp3 + 0.5f);
				break;

			case 337:
				tmp1 = (double)damage;
				tmp2 = tmp1 * 0.1f;
				tmp3 = tmp1 - tmp2;
				damage = (int)(tmp3 + 0.5f);
				break;
			}
			if (damage <= 0) damage = 0;

			remain_life = m_game->m_client_list[target_h]->m_item_list[index]->m_instance.cur_durability;
			if (remain_life <= damage) {
				m_game->m_item_manager->item_deplete_handler(target_h, index, true);
			}
			else {
				m_game->m_client_list[target_h]->m_item_list[index]->m_instance.cur_durability -= damage;
				m_game->send_notify_msg(0, target_h, Notify::CurDurability, index, m_game->m_client_list[target_h]->m_item_list[index]->m_instance.cur_durability, 0, 0);
			}
		}

		if (m_game->m_client_list[target_h]->m_add_abs_magical_defense != 0) {
			tmp1 = (double)damage;
			tmp2 = (double)m_game->m_client_list[target_h]->m_add_abs_magical_defense;
			tmp3 = (tmp2 / 100.0f) * tmp1;
			damage = damage - (int)tmp3;
		}

		if (target_type == hb::shared::owner_class::Player) {
			damage -= (hb::server::random_util::dice(1, m_game->m_client_list[target_h]->m_vit / 10) - 1);
			if (damage <= 0) damage = 0;
		}

		if (m_game->m_client_list[target_h]->m_magic_effect_status[hb::shared::magic::Protect] == 2)
			damage = damage / 2;

		if ((m_game->m_client_list[target_h]->m_is_lucky_effect) &&
			(hb::server::random_util::dice(1, 10) == 5) && (m_game->m_client_list[target_h]->m_hp <= damage)) {
			damage = m_game->m_client_list[target_h]->m_hp - 1;
		}

		if ((attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[target_h]->m_is_special_ability_enabled)) {
			switch (m_game->m_client_list[target_h]->m_special_ability_type) {
			case 51:
			case 52:
				return;
			}
		}

		// The damage listeners stamp the damage time and interrupt a cast (reactions.cpp).
		health::apply_delta(*m_game, health::player(target_h), -damage, {attacker_h, attacker_type}, hp_cause::spell);
		if (m_game->m_client_list[target_h]->m_hp <= 0) {
			client_killed_handler(target_h, attacker_h, attacker_type, damage);
		}
		else {
			if (damage > 0) {
				if (m_game->m_client_list[target_h]->m_add_trans_mana > 0) {
					tmp1 = (double)m_game->m_client_list[target_h]->m_add_trans_mana;
					tmp2 = (double)damage;
					tmp3 = (tmp1 / 100.0f) * tmp2 + 1.0f;

					temp = hb::server::player_stats::get_max_mp(*m_game, target_h);
					m_game->m_client_list[target_h]->m_mp += (int)tmp3;
					if (m_game->m_client_list[target_h]->m_mp > temp) m_game->m_client_list[target_h]->m_mp = temp;
				}

				if (m_game->m_client_list[target_h]->m_add_charge_critical > 0) {
					if (hb::server::random_util::dice(1, 100) <= static_cast<uint32_t>(m_game->m_client_list[target_h]->m_add_charge_critical)) {
						max_super_attack = (m_game->m_client_list[target_h]->m_level / 10);
						if (m_game->m_client_list[target_h]->m_super_attack_left < max_super_attack) m_game->m_client_list[target_h]->m_super_attack_left++;
						m_game->send_notify_msg(0, target_h, Notify::SuperAttackLeft, 0, 0, 0, 0);
					}
				}

				if ((attacker_type == hb::shared::owner_class::Player) && (m_game->m_map_list[m_game->m_client_list[attacker_h]->m_map_index]->m_is_fight_zone))
					move_damage = 80;
				else move_damage = 50;

				tgt_x = m_game->m_client_list[target_h]->m_x;
				tgt_y = m_game->m_client_list[target_h]->m_y;

				if ((damage >= move_damage) && !(tgt_x == atk_x && tgt_y == atk_y)) {
					if (tgt_x == atk_x) {
						if (tgt_y > atk_y) damage_move_dir = direction::south;
						else if (tgt_y < atk_y) damage_move_dir = direction::north;
					}
					else if (tgt_x > atk_x) {
						if (tgt_y == atk_y)     damage_move_dir = direction::east;
						else if (tgt_y > atk_y) damage_move_dir = direction::southeast;
						else if (tgt_y < atk_y) damage_move_dir = direction::northeast;
					}
					else if (tgt_x < atk_x) {
						if (tgt_y == atk_y)     damage_move_dir = direction::west;
						else if (tgt_y > atk_y) damage_move_dir = direction::southwest;
						else if (tgt_y < atk_y) damage_move_dir = direction::northwest;
					}

					m_game->m_client_list[target_h]->m_last_damage = damage;
					m_game->send_notify_msg(0, target_h, Notify::Hp, 0, 0, 0, 0);
					m_game->send_notify_msg(0, target_h, Notify::DamageMove, damage_move_dir, damage, 0, 0);
				}
				else {
					m_game->send_notify_msg(0, target_h, Notify::Hp, 0, 0, 0, 0);
					hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, target_h, hb::shared::owner_class::Player, Type::Damage, damage, 0, 0);
				}

				if (m_game->m_client_list[target_h]->m_skill_using_status[19] != true) {
					m_game->m_map_list[m_game->m_client_list[target_h]->m_map_index]->clear_owner(0, target_h, hb::shared::owner_class::Player, m_game->m_client_list[target_h]->m_x, m_game->m_client_list[target_h]->m_y);
					m_game->m_map_list[m_game->m_client_list[target_h]->m_map_index]->set_owner(target_h, hb::shared::owner_class::Player, m_game->m_client_list[target_h]->m_x, m_game->m_client_list[target_h]->m_y);
				}

				if (m_game->m_client_list[target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] != 0) {
					m_game->send_notify_msg(0, target_h, Notify::MagicEffectOff, hb::shared::magic::HoldObject, m_game->m_client_list[target_h]->m_magic_effect_status[hb::shared::magic::HoldObject], 0, 0);

					m_game->m_client_list[target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] = 0;
					m_game->m_delay_event_manager->remove_from_delay_event_list(target_h, hb::shared::owner_class::Player, hb::shared::magic::HoldObject);
				}
			}
		}
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[target_h] == 0) return;
		if (m_game->m_npc_list[target_h]->m_hp <= 0) return;
		if ((m_game->m_is_crusade_mode) && (attacker_side == m_game->m_npc_list[target_h]->m_side)) return;

		switch (m_game->m_npc_list[target_h]->m_action_limit) {
		case 1:
		case 2:
		case 4:
			return;
		}

		if (attacker_type == hb::shared::owner_class::Player) {
			switch (m_game->m_npc_list[target_h]->m_type) {
			case 40:
			case 41:
				if ((m_game->m_client_list[attacker_h]->m_side == 0) || (m_game->m_npc_list[target_h]->m_side == m_game->m_client_list[attacker_h]->m_side)) return;
				break;
			}
		}

		switch (m_game->m_npc_list[target_h]->m_type) {
		case 67: // McGaffin
		case 68: // Perry
		case 69: // Devlin
			damage = 0;
			break;
		}

		if (m_game->m_npc_list[target_h]->m_abs_damage > 0) {
			tmp1 = (double)damage;
			tmp2 = (double)(m_game->m_npc_list[target_h]->m_abs_damage) / 100.0f;
			tmp3 = tmp1 * tmp2;
			tmp2 = tmp1 - tmp3;
			damage = (int)tmp2;
			if (damage < 0) damage = 1;
		}

		if (m_game->m_npc_list[target_h]->m_magic_effect_status[hb::shared::magic::Protect] == 2)
			damage = damage / 2;

		health::apply_delta(*m_game, health::npc(target_h), -damage, {attacker_h, attacker_type}, hp_cause::spell);
		if (m_game->m_npc_list[target_h]->m_hp < 0) {
			m_game->m_entity_manager->on_entity_killed(target_h, attacker_h, attacker_type, damage);
		}
		else {

			switch (attacker_type) {
			case hb::shared::owner_class::Player:
				if ((m_game->m_npc_list[target_h]->m_type != 21) && (m_game->m_npc_list[target_h]->m_type != 55) && (m_game->m_npc_list[target_h]->m_type != 56)
					&& (m_game->m_npc_list[target_h]->m_side == attacker_side)) return;
				break;

			case hb::shared::owner_class::Npc:
				if (m_game->m_npc_list[attacker_h]->m_side == m_game->m_npc_list[target_h]->m_side) return;
				break;
			}

			hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, target_h, hb::shared::owner_class::Npc, Type::Damage, damage, 0, 0);

			if ((hb::server::random_util::dice(1, 3) == 2) && (m_game->m_npc_list[target_h]->m_action_limit == 0)) {

				if ((attacker_type == hb::shared::owner_class::Npc) &&
					(m_game->m_npc_list[attacker_h]->m_type == m_game->m_npc_list[target_h]->m_type) &&
					(m_game->m_npc_list[attacker_h]->m_side == m_game->m_npc_list[target_h]->m_side)) return;

				m_game->m_npc_list[target_h]->m_behavior = Behavior::Attack;
				m_game->m_npc_list[target_h]->m_behavior_turn_count = 0;
				m_game->m_npc_list[target_h]->m_target_index = attacker_h;
				m_game->m_npc_list[target_h]->m_target_type = attacker_type;

				m_game->m_npc_list[target_h]->m_time = time;

				if (m_game->m_npc_list[target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] != 0) {
					m_game->m_npc_list[target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] = 0;
					m_game->m_delay_event_manager->remove_from_delay_event_list(target_h, hb::shared::owner_class::Npc, hb::shared::magic::HoldObject);
				}

				uint32_t exp;

				if ((m_game->m_npc_list[target_h]->m_no_die_remain_exp > 0) && (m_game->m_npc_list[target_h]->m_is_summoned != true) &&
					(attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[attacker_h] != 0)) {
					if (m_game->m_npc_list[target_h]->m_no_die_remain_exp > static_cast<uint32_t>(damage)) {
						exp = damage;
						if ((m_game->m_is_crusade_mode) && (exp > 10)) exp = 10;

						if (m_game->m_client_list[attacker_h]->m_add_exp > 0) {
							tmp1 = (double)m_game->m_client_list[attacker_h]->m_add_exp;
							tmp2 = (double)exp;
							tmp3 = (tmp1 / 100.0f) * tmp2;
							exp += (uint32_t)tmp3;
						}

						if (m_game->m_client_list[attacker_h]->m_level > 100) {
							switch (m_game->m_npc_list[target_h]->m_type) {
							case 55:
							case 56:
								exp = 0;
								break;
							default: break;
							}
						}

						if (exp)
							hb::server::player_progression::get_exp(*m_game, attacker_h, exp); //m_game->m_client_list[attacker_h]->m_exp_stock += exp;     //damage;
						else hb::server::player_progression::get_exp(*m_game, attacker_h, (exp / 2)); //m_game->m_client_list[attacker_h]->m_exp_stock += (exp/2); //(damage/2);
						m_game->m_npc_list[target_h]->m_no_die_remain_exp -= damage;
					}
					else {
						exp = m_game->m_npc_list[target_h]->m_no_die_remain_exp;
						if ((m_game->m_is_crusade_mode) && (exp > 10)) exp = 10;

						if (m_game->m_client_list[attacker_h]->m_add_exp > 0) {
							tmp1 = (double)m_game->m_client_list[attacker_h]->m_add_exp;
							tmp2 = (double)exp;
							tmp3 = (tmp1 / 100.0f) * tmp2;
							exp += (uint32_t)tmp3;
						}

						if (m_game->m_client_list[attacker_h]->m_level > 100) {
							switch (m_game->m_npc_list[target_h]->m_type) {
							case 55:
							case 56:
								exp = 0;
								break;
							default: break;
							}
						}

						if (exp)
							hb::server::player_progression::get_exp(*m_game, attacker_h, exp); //m_game->m_client_list[attacker_h]->m_exp_stock += exp;     //m_game->m_npc_list[target_h]->m_no_die_remain_exp;
						else hb::server::player_progression::get_exp(*m_game, attacker_h, (exp / 2)); //m_game->m_client_list[attacker_h]->m_exp_stock += (exp/2); //(m_game->m_npc_list[target_h]->m_no_die_remain_exp/2);
						m_game->m_npc_list[target_h]->m_no_die_remain_exp = 0;
					}
				}
			}
		}
		break;
	}
}

void CombatManager::effect_hp_up_spot(short attacker_h, char attacker_type, short target_h, char target_type, short v1, short v2, short v3)
{
	int hp, max_hp;
	uint32_t time = GameClock::GetTimeMS();

	if (attacker_type == hb::shared::owner_class::Player)
		if (m_game->m_client_list[attacker_h] == 0) return;

	hp = hb::server::random_util::dice(v1, v2) + v3;

	switch (target_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[target_h] == 0) return;
		if (m_game->m_client_list[target_h]->m_is_killed) return;
		if (hb::server::forced_logout::is_untouchable(*m_game, target_h, target_type)) return;
		max_hp = (3 * m_game->m_client_list[target_h]->m_vit) + (2 * m_game->m_client_list[target_h]->m_level) + ((m_game->m_client_list[target_h]->m_str + m_game->m_client_list[target_h]->m_angelic_str) / 2);
		if (m_game->m_client_list[target_h]->m_side_effect_max_hp_down != 0)
			max_hp = max_hp - (max_hp / m_game->m_client_list[target_h]->m_side_effect_max_hp_down);
		if (m_game->m_client_list[target_h]->m_hp < max_hp) {
			health::apply_delta(*m_game, health::player(target_h), hp, {attacker_h, attacker_type}, hp_cause::heal_spell,
				{.max = max_hp, .floor = 1});
			m_game->send_notify_msg(0, target_h, Notify::Hp, 0, 0, 0, 0);
		}
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[target_h] == 0) return;
		if (m_game->m_npc_list[target_h]->m_hp <= 0) return;
		if (m_game->m_npc_list[target_h]->m_is_killed) return;
		max_hp = m_game->m_npc_list[target_h]->m_max_hp;
		if (m_game->m_npc_list[target_h]->m_hp < max_hp) {
			health::apply_delta(*m_game, health::npc(target_h), hp, {attacker_h, attacker_type}, hp_cause::heal_spell,
				{.max = max_hp, .floor = 1});
		}
		break;
	}
}

void CombatManager::effect_sp_down_spot(short attacker_h, char attacker_type, short target_h, char target_type, short v1, short v2, short v3)
{
	int sp, max_sp;
	uint32_t time = GameClock::GetTimeMS();

	if (attacker_type == hb::shared::owner_class::Player)
		if (m_game->m_client_list[attacker_h] == 0) return;

	sp = hb::server::random_util::dice(v1, v2) + v3;

	switch (target_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[target_h] == 0) return;
		if (m_game->m_client_list[target_h]->m_is_killed) return;

		if (m_game->m_client_list[target_h]->m_status.slate_invincible) return;
		if (hb::server::forced_logout::is_untouchable(*m_game, target_h, target_type)) return;

		max_sp = (2 * (m_game->m_client_list[target_h]->m_str + m_game->m_client_list[target_h]->m_angelic_str)) + (2 * m_game->m_client_list[target_h]->m_level);
		if (m_game->m_client_list[target_h]->m_sp > 0) {

			if (m_game->m_client_list[target_h]->m_time_left_firm_stamina == 0) {
				m_game->m_client_list[target_h]->m_sp -= sp;
				if (m_game->m_client_list[target_h]->m_sp < 0) m_game->m_client_list[target_h]->m_sp = 0;
				m_game->send_notify_msg(0, target_h, Notify::Sp, 0, 0, 0, 0);
			}
		}
		break;

	case hb::shared::owner_class::Npc:
		break;
	}
}

void CombatManager::effect_sp_up_spot(short attacker_h, char attacker_type, short target_h, char target_type, short v1, short v2, short v3)
{
	int sp, max_sp;
	uint32_t time = GameClock::GetTimeMS();

	if (attacker_type == hb::shared::owner_class::Player)
		if (m_game->m_client_list[attacker_h] == 0) return;

	sp = hb::server::random_util::dice(v1, v2) + v3;

	switch (target_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[target_h] == 0) return;
		if (m_game->m_client_list[target_h]->m_is_killed) return;
		if (hb::server::forced_logout::is_untouchable(*m_game, target_h, target_type)) return;

		max_sp = (2 * (m_game->m_client_list[target_h]->m_str + m_game->m_client_list[target_h]->m_angelic_str)) + (2 * m_game->m_client_list[target_h]->m_level);
		if (m_game->m_client_list[target_h]->m_sp < max_sp) {
			m_game->m_client_list[target_h]->m_sp += sp;

			if (m_game->m_client_list[target_h]->m_sp > max_sp)
				m_game->m_client_list[target_h]->m_sp = max_sp;

			m_game->send_notify_msg(0, target_h, Notify::Sp, 0, 0, 0, 0);
		}
		break;

	case hb::shared::owner_class::Npc:
		break;
	}
}

bool CombatManager::check_resisting_magic_success(direction attacker_dir, short target_h, char target_type, int hit_ratio)
{
	double tmp1, tmp2, tmp3;
	int    target_magic_resist_ratio, dest_hit_ratio, result;
	direction target_dir;
	char   protect;

	// The three resist checks are the one way in for every harmful effect: an untouchable player resists (HH-0465)
	if (hb::server::forced_logout::is_untouchable(*m_game, target_h, target_type)) return true;

	switch (target_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[target_h] == 0) return false;
		if (m_game->m_map_list[m_game->m_client_list[target_h]->m_map_index]->m_is_attack_enabled == false) return false;

		if (m_game->m_client_list[target_h]->m_status.slate_invincible) return true;
		target_dir = m_game->m_client_list[target_h]->m_dir;
		target_magic_resist_ratio = m_game->m_client_list[target_h]->m_skill_mastery[3] + m_game->m_client_list[target_h]->m_add_magic_resistance;
		if ((m_game->m_client_list[target_h]->m_mag + m_game->m_client_list[target_h]->m_angelic_mag) > 50)
			target_magic_resist_ratio += ((m_game->m_client_list[target_h]->m_mag + m_game->m_client_list[target_h]->m_angelic_mag) - 50);
		target_magic_resist_ratio += m_game->m_client_list[target_h]->m_add_resist_magic;
		protect = m_game->m_client_list[target_h]->m_magic_effect_status[hb::shared::magic::Protect];
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[target_h] == 0) return false;
		target_dir = m_game->m_npc_list[target_h]->m_dir;
		target_magic_resist_ratio = m_game->m_npc_list[target_h]->m_resist_magic;
		protect = m_game->m_npc_list[target_h]->m_magic_effect_status[hb::shared::magic::Protect];
		break;

	default:
		// An empty tile (or any other owner class) holds nothing that could resist (HH-0238)
		return false;
	}

	if (protect == 5) return true;

	if ((hit_ratio < 1000) && (protect == 2)) return true;
	if (hit_ratio >= 10000) hit_ratio -= 10000;
	if (target_magic_resist_ratio < 1) target_magic_resist_ratio = 1;
	if (target_h < MaxClients)
	{
		if ((attacker_dir != 0) && (m_game->m_client_list[target_h] != 0) && (m_game->m_client_list[target_h]->m_hero_armour_bonus == 2)) {
			hit_ratio += 50;
		}
	}

	tmp1 = (double)(hit_ratio);
	tmp2 = (double)(target_magic_resist_ratio);
	tmp3 = (tmp1 / tmp2) * 50.0f;
	dest_hit_ratio = (int)(tmp3);

	if (dest_hit_ratio < m_game->m_minimum_hit_ratio) dest_hit_ratio = m_game->m_minimum_hit_ratio;
	if (dest_hit_ratio > m_game->m_maximum_hit_ratio) dest_hit_ratio = m_game->m_maximum_hit_ratio;
	if (dest_hit_ratio >= 100) return false;

	result = hb::server::random_util::dice(1, 100);
	if (result <= dest_hit_ratio) return false;

	if (target_type == hb::shared::owner_class::Player)
		m_game->m_skill_manager->calculate_ssn_skill_index(target_h, 3, 1);
	return true;
}

bool CombatManager::check_resisting_ice_success(direction attacker_dir, short target_h, char target_type, int hit_ratio)
{
	int    target_ice_resist_ratio, result;

	if (hb::server::forced_logout::is_untouchable(*m_game, target_h, target_type)) return true;

	switch (target_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[target_h] == 0) return false;
		if (m_game->m_client_list[target_h]->m_admin_level > 0) return true; // 3.82: admins are immune to freezing
		target_ice_resist_ratio = m_game->m_client_list[target_h]->m_add_abs_water * 2; // Abs Ice may prevent spell freeze
		if (m_game->m_client_list[target_h]->m_warm_effect_time == 0) {
		}
		else if ((GameClock::GetTimeMS() - m_game->m_client_list[target_h]->m_warm_effect_time) < 1000 * 30) return true;
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[target_h] == 0) return false;
		target_ice_resist_ratio = m_game->m_npc_list[target_h]->m_resist_magic / 2;
		break;

	default:
		// Any other owner class holds nothing that could resist; never leave the ratio unset (HH-0245)
		return false;
	}

	if (target_ice_resist_ratio < 10) target_ice_resist_ratio = 10;

	result = hb::server::random_util::dice(1, 100 + hit_ratio);
	if (result <= target_ice_resist_ratio) return true;

	return false;
}

bool CombatManager::analyze_criminal_action(int client_h, short dX, short dY, bool is_check)
{
	int   naming_value, tX, tY;
	short owner_h;
	char  owner_type, name[hb::shared::limits::CharNameLen];
	char  npc_waypoint[11];

	if (m_game->m_client_list[client_h] == 0) return false;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return false;
	if (m_game->m_is_crusade_mode) return false;

	m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->get_owner(&owner_h, &owner_type, dX, dY);

	if ((owner_type == hb::shared::owner_class::Player) && (m_game->m_client_list[owner_h] != 0)) {
		if (get_is_player_hostile(client_h, owner_h) != true) {
			if (is_check) return true;

			// Guards exist on three maps only; each map has its own side (npc_type 21: s1 Aresden, s2 Elvine, s0 neutral)
			constexpr char guard_side_aresden = 1;
			constexpr char guard_side_elvine = 2;
			constexpr char guard_side_neutral = 0;
			char guard_side = -1;
			if (strcmp(m_game->m_client_list[client_h]->m_map_name, "aresden") == 0)
				guard_side = guard_side_aresden;
			else if (strcmp(m_game->m_client_list[client_h]->m_map_name, "elvine") == 0)
				guard_side = guard_side_elvine;
			else  if (strcmp(m_game->m_client_list[client_h]->m_map_name, "default") == 0)
				guard_side = guard_side_neutral;

			naming_value = m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->get_empty_naming_value();
			if (naming_value == -1) {

			}
			else {
				std::memset(npc_waypoint, 0, sizeof(npc_waypoint));
				std::memset(name, 0, sizeof(name));
				std::snprintf(name, sizeof(name), "XX%d", naming_value);
				name[0] = '_';
				name[1] = m_game->m_client_list[client_h]->m_map_index + 65;

				tX = (int)m_game->m_client_list[client_h]->m_x;
				tY = (int)m_game->m_client_list[client_h]->m_y;
				int npc_config_id = (guard_side == -1) ? -1 : m_game->m_entity_manager->find_npc_config_id(hb::shared::owner::Guard, guard_side);
				if (m_game->m_entity_manager->create_new_npc(npc_config_id, name, m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_name, 0, 0, MoveType::Random,
					&tX, &tY, npc_waypoint, 0, 0, -1, false, true) == false) {
					m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_naming_value_empty(naming_value);
				}
				else {
					if (m_game->m_entity_manager != 0) m_game->m_entity_manager->set_npc_attack_mode(name, client_h, hb::shared::owner_class::Player, true);
				}
			}
		}
	}
	return false;
}

bool CombatManager::get_is_player_hostile(int client_h, int owner_h)
{
	if (m_game->m_client_list[client_h] == 0) return false;
	if (m_game->m_client_list[owner_h] == 0) return false;

	if (client_h == owner_h) return true;

	if (m_game->m_client_list[client_h]->m_side == 0) {
		if (m_game->m_client_list[owner_h]->m_player_kill_count != 0)
			return true;
		else return false;
	}
	else {
		if (m_game->m_client_list[client_h]->m_side != m_game->m_client_list[owner_h]->m_side) {
			if (m_game->m_client_list[owner_h]->m_side == 0) {
				if (m_game->m_client_list[owner_h]->m_player_kill_count != 0)
					return true;
				else return false;
			}
			else return true;
		}
		else {
			if (m_game->m_client_list[owner_h]->m_player_kill_count != 0)
				return true;
			else return false;
		}
	}

	return false;
}

int CombatManager::poison_cure_chance(const CClient& client) const
{
	return std::max(client.m_skill_mastery[23] - 10 + client.m_add_poison_resistance, 10);
}

void CombatManager::poison_effect(int client_h, int v1)
{
	int poison_level, damage, prev_hp, prob;

	if (m_game->m_client_list[client_h] == 0)     return;
	if (m_game->m_client_list[client_h]->m_is_killed) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;

	if (m_game->m_client_list[client_h]->m_is_gm_mode)
	{
		m_game->m_client_list[client_h]->m_is_poisoned = false;
		m_game->m_status_effect_manager->set_poison_flag(client_h, hb::shared::owner_class::Player, false);
		m_game->send_notify_msg(0, client_h, Notify::MagicEffectOff, hb::shared::magic::Poison, 0, 0, 0);
		return;
	}

	poison_level = m_game->m_client_list[client_h]->m_poison_level;

	damage = hb::server::random_util::dice(1, poison_level);

	prev_hp = m_game->m_client_list[client_h]->m_hp;
	health::apply_delta(*m_game, health::player(client_h), -damage, {}, hp_cause::poison, {.floor = 1});

	if (prev_hp != m_game->m_client_list[client_h]->m_hp)
	{
		m_game->send_notify_msg(0, client_h, Notify::Hp, 0, 0, 0, 0);
		char buf[64]{};
		std::snprintf(buf, sizeof(buf), "You took -%d poison damage.", damage);
		m_game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, buf);
	}

	prob = poison_cure_chance(*m_game->m_client_list[client_h]);
	if (hb::server::random_util::dice(1, 100) <= static_cast<uint32_t>(prob)) {
		m_game->m_client_list[client_h]->m_is_poisoned = false;
		m_game->m_status_effect_manager->set_poison_flag(client_h, hb::shared::owner_class::Player, false);
		m_game->send_notify_msg(0, client_h, Notify::MagicEffectOff, hb::shared::magic::Poison, 0, 0, 0);
		m_game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Poison has been cured.");
	}
}

bool CombatManager::check_resisting_poison_success(short owner_h, char owner_type)
{
	int resist, result;

	if (hb::server::forced_logout::is_untouchable(*m_game, owner_h, owner_type)) return true;

	switch (owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[owner_h] == 0) return false;
		resist = m_game->m_client_list[owner_h]->m_skill_mastery[23] + m_game->m_client_list[owner_h]->m_add_poison_resistance;
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[owner_h] == 0) return false;
		resist = 0;
		break;
	}

	result = hb::server::random_util::dice(1, 100);
	if (result >= resist)
		return false;

	if (owner_type == hb::shared::owner_class::Player)
		m_game->m_skill_manager->calculate_ssn_skill_index(owner_h, 23, 1);

	return true;
}

int CombatManager::get_player_relationship_raw(int client_h, int opponent_h)
{
	int ret;

	if (m_game->m_client_list[client_h] == 0) return 0;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return 0;

	if (m_game->m_client_list[opponent_h] == 0) return 0;
	if (m_game->m_client_list[opponent_h]->m_is_init_complete == false) return 0;

	ret = 0;

	if (m_game->m_client_list[client_h]->m_player_kill_count != 0) {
		if ((memcmp(m_game->m_client_list[client_h]->m_location, m_game->m_client_list[opponent_h]->m_location, 10) == 0) &&
			(memcmp(m_game->m_client_list[client_h]->m_location, "NONE", 4) != 0) && (memcmp(m_game->m_client_list[opponent_h]->m_location, "NONE", 4) != 0)) {
			ret = 7;
		}
		else ret = 2;
	}
	else if (m_game->m_client_list[opponent_h]->m_player_kill_count != 0) {
		if ((memcmp(m_game->m_client_list[client_h]->m_location, m_game->m_client_list[opponent_h]->m_location, 10) == 0) &&
			(memcmp(m_game->m_client_list[client_h]->m_location, "NONE", 4) != 0))
			ret = 6;
		else ret = 2;
	}
	else {
		if (m_game->m_client_list[client_h]->m_side != m_game->m_client_list[opponent_h]->m_side) {
			if ((m_game->m_client_list[client_h]->m_side != 0) && (m_game->m_client_list[opponent_h]->m_side != 0)) {
				ret = 2;
			}
			else {
				ret = 0;
			}
		}
		else {
			// Without guilds, same-faction players are allies and different factions are enemies
			if ((memcmp(m_game->m_client_list[client_h]->m_location, m_game->m_client_list[opponent_h]->m_location, 10) == 0) &&
				(memcmp(m_game->m_client_list[client_h]->m_location, "NONE", 4) != 0) &&
				(memcmp(m_game->m_client_list[opponent_h]->m_location, "NONE", 4) != 0)) {
				ret = 4;
			}
			else ret = 1;
		}
	}

	return ret;
}

EntityRelationship CombatManager::get_player_relationship(int owner_h, int viewer_h)
{
	if (m_game->m_client_list[owner_h] == 0 || m_game->m_client_list[viewer_h] == 0)
		return EntityRelationship::Neutral;

	if (m_game->m_client_list[viewer_h]->m_player_kill_count != 0)
		return EntityRelationship::Enemy;

	if (m_game->m_client_list[owner_h]->m_player_kill_count != 0)
		return EntityRelationship::PK;

	if (m_game->m_client_list[owner_h]->m_side == 0 || m_game->m_client_list[viewer_h]->m_side == 0)
		return EntityRelationship::Neutral;

	if (m_game->m_client_list[owner_h]->m_side == m_game->m_client_list[viewer_h]->m_side)
		return EntityRelationship::Friendly;

	if (m_game->m_is_crusade_mode)
		return EntityRelationship::Enemy;

	if (!m_game->m_client_list[viewer_h]->m_is_player_civil && !m_game->m_client_list[owner_h]->m_is_player_civil)
		return EntityRelationship::Enemy;

	return EntityRelationship::Neutral;
}

namespace hb::server::combat
{
	// StormBringer: a long sword with its own normal swing (type 5) and critical (type 30), as the client picks them (client/combat_system.cpp get_attack_type).
	constexpr int storm_bringer_id = 845;

	/// <summary>The item id in the hand the weapon class is read from (CClient::get_equipped_weapon_class), -1 for none.</summary>
	int equipped_weapon_id(const CClient& client)
	{
		int slot = client.m_item_equipment_status[to_int(EquipPos::RightHand)];
		if (slot == -1) slot = client.m_item_equipment_status[to_int(EquipPos::TwoHand)];
		if (slot == -1 || client.m_item_list[slot] == nullptr) return -1;
		return client.m_item_list[slot]->m_id_num;
	}

} // namespace hb::server::combat

/// <summary>Replaces the player's attack type with one the server accepts for its weapon and mastery, falling back to a plain swing.</summary>
/// <tags>attack type, critical, stormbringer</tags>
/// <remarks>A critical the player cannot make falls back to a plain swing (2.20 _CheckAttackType); since HH-0270 H1 so does a critical for another weapon class than the equipped one, a StormBringer type without the StormBringer, and any type the client never sends. The honest set (client/combat_system.cpp get_attack_type, client/game.cpp execute_swing): 0 a bow with no arrows, 1, 2 a bow, 5 the StormBringer, 20-27 the criticals and 30 the StormBringer critical.</remarks>
void CombatManager::check_attack_type(int client_h, short* spType)
{
	CClient* client = m_game->m_client_list[client_h];
	if (client == nullptr) return;
	const auto wc = client->get_equipped_weapon_class();
	const bool storm_bringer = hb::server::combat::equipped_weapon_id(*client) == hb::server::combat::storm_bringer_id;
	// A critical needs a count left, full mastery of its skill and a weapon of its class.
	const auto critical_allowed = [&](int skill, bool weapon_fits)
	{
		return weapon_fits && client->m_super_attack_left > 0 && client->m_skill_mastery[skill] >= 100;
	};
	constexpr short plain_swing = 1;

	switch (*spType) {
	case 0:
	case 1:
		break;

	case 2:
		if (client->m_arrow_index == -1) *spType = 0;
		if (wc != weapon_class::bow) *spType = plain_swing;
		break;

	case 5:
		if (!storm_bringer) *spType = plain_swing;
		break;

	case 20:
		if (!critical_allowed(5, wc == weapon_class::none)) *spType = plain_swing;
		break;

	case 21:
		if (!critical_allowed(7, wc == weapon_class::dagger || wc == weapon_class::short_sword)) *spType = plain_swing;
		break;

	case 22:
		if (!critical_allowed(9, wc == weapon_class::fencing)) *spType = plain_swing;
		break;

	case 23:
		if (!critical_allowed(8, wc == weapon_class::long_sword)) *spType = plain_swing;
		break;

	case 24:
		if (!critical_allowed(10, wc == weapon_class::axe)) *spType = plain_swing;
		break;

	case 25:
		if (!critical_allowed(6, true)) *spType = 2;
		if (client->m_arrow_index == -1) *spType = 0;
		if (wc != weapon_class::bow) *spType = plain_swing;
		break;

	case 26:
		if (!critical_allowed(14, wc == weapon_class::hammer)) *spType = plain_swing;
		break;

	case 27:
		if (!critical_allowed(21, wc == weapon_class::wand)) *spType = plain_swing;
		break;

	case 30:
		if (!storm_bringer) *spType = plain_swing;
		else if (!critical_allowed(8, true)) *spType = 5;
		break;

	default:
	{
		// No client sends it: a forged packet. Logged, capped per player, and swung as a plain swing.
		const hb::server::refusal_log_limiter::verdict logged =
			client->m_action_state.refusal_log().note(std::chrono::steady_clock::now());
		if (logged.suppressed > 0)
		{
			hb::logger::warn<log_channel::security>("{} further attack type refusal(s) not logged for player={}",
				logged.suppressed, client->m_char_name);
		}
		if (logged.log)
		{
			hb::logger::warn<log_channel::security>("Attack type refused: IP={} player={} type={}, swung as a plain swing",
				client->m_ip_address, client->m_char_name, *spType);
		}
		*spType = plain_swing;
		break;
	}
	}
}

bool CombatManager::in_swing_reach(int client_h, short type, short dX, short dY, short owner, char owner_type) const
{
	const CClient* client = m_game->m_client_list[client_h];
	if (client == nullptr) return false;
	int reach = attack_reach(type);
	// The large target rule, keyed on the NPC on the target tile.
	if (owner_type == hb::shared::owner_class::Npc && owner > 0 && owner < MaxNpcs && m_game->m_npc_list[owner] != nullptr)
	{
		reach = reach_against(reach, m_game->m_npc_list[owner]->m_type);
	}
	return std::abs(client->m_x - dX) <= reach && std::abs(client->m_y - dY) <= reach;
}

bool CombatManager::in_shot_range(int client_h, int x, int y) const
{
	const CClient* client = m_game->m_client_list[client_h];
	return client != nullptr && in_cast_range(x - client->m_x, y - client->m_y);
}

bool CombatManager::swing_admitted(int client_h, char target_type) const
{
	const CClient* client = m_game->m_client_list[client_h];
	if (client == nullptr) return false;
	const CMap* map = m_game->m_map_list[client->m_map_index];
	if (map == nullptr || !map->m_is_attack_enabled) return false;
	if (!m_game->m_is_crusade_mode && client->m_is_player_civil && target_type == hb::shared::owner_class::Player) return false;
	return client->m_appearance.is_walking; // war mode
}

bool CombatManager::is_live_target(short owner, char owner_type) const
{
	switch (owner_type)
	{
	case hb::shared::owner_class::Player:
		return owner > 0 && owner < MaxClients && m_game->m_client_list[owner] != nullptr && !m_game->m_client_list[owner]->m_is_killed;
	case hb::shared::owner_class::Npc:
		return owner > 0 && owner < MaxNpcs && m_game->m_npc_list[owner] != nullptr && m_game->m_npc_list[owner]->m_hp > 0;
	default:
		return false;
	}
}

void CombatManager::reveal_swinger(int client_h, short owner, char owner_type)
{
	if (!swing_admitted(client_h, owner_type) || !is_live_target(owner, owner_type)) return;
	CClient& client = *m_game->m_client_list[client_h];
	if (!client.m_status.invisibility) return;
	m_game->m_status_effect_manager->set_invisibility_flag(client_h, hb::shared::owner_class::Player, false);
	m_game->m_delay_event_manager->remove_from_delay_event_list(client_h, hb::shared::owner_class::Player, hb::shared::magic::Invisibility);
	client.m_magic_effect_status[hb::shared::magic::Invisibility] = 0;
}

void CombatManager::check_fire_bluring(char map_index, int sX, int sY)
{
	int item_num;

	for(int ix = sX - 1; ix <= sX + 1; ix++)
		for(int iy = sY - 1; iy <= sY + 1; iy++) {
			item_num = m_game->m_map_list[map_index]->check_item(ix, iy);

			switch (item_num) {
			case 355:
			{
				CItem* remain = nullptr;
				CItem* item = m_game->m_map_list[map_index]->get_item(ix, iy, &remain);
				if (item != nullptr) delete item;
				m_game->m_dynamic_object_manager->add_dynamic_object_list(0, 0, dynamic_object::Fire, map_index, ix, iy, 6000);

				hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::SetItem, map_index, ix, iy, remain);
				break;
			}
			}
		}
}

int CombatManager::get_weapon_skill_type(int client_h)
{
	if (m_game->m_client_list[client_h] == 0) return 0;

	auto wc = m_game->m_client_list[client_h]->get_equipped_weapon_class();

	switch (wc) {
	case weapon_class::none:        return 5;  // hand combat
	case weapon_class::dagger:      return 7;  // short sword / dagger
	case weapon_class::short_sword: return 7;  // short sword
	case weapon_class::long_sword:  return 8;  // long sword
	case weapon_class::fencing:     return 9;  // fencing
	case weapon_class::axe:         return 10; // axe
	case weapon_class::hammer:      return 14; // hammer / club
	case weapon_class::wand:        return 21; // staff / wand
	case weapon_class::bow:         return 6;  // archery
	default:                        return 1;
	}
}

int CombatManager::get_combo_attack_bonus(int skill, int combo_count)
{
	if (combo_count <= 1) return 0;
	if (combo_count > 6) return 0;
	switch (skill) {
	case 5:
		return ___iCAB5[combo_count];
		break;
	case 6:
		return ___iCAB6[combo_count];
		break;
	case 7:
		return ___iCAB7[combo_count];
		break;
	case 8:
		return ___iCAB8[combo_count];
		break;
	case 9:
		return ___iCAB9[combo_count];
		break;
	case 10:
		return ___iCAB10[combo_count];
		break;
	case 14:
		return ___iCAB6[combo_count];
		break;
	case 21:
		return ___iCAB10[combo_count];
		break;
	}

	return 0;
}

void CombatManager::armor_life_decrement(int attacker_h, int target_h, char owner_type, int value)
{
	int temp;

	hb::logger::debug<log_channel::events>("armor_life_decrement: attacker={} target={} owner_type={} value={}", attacker_h, target_h, (int)owner_type, value);

	if (m_game->m_client_list[attacker_h] == 0) { hb::logger::debug<log_channel::events>("armor_life_decrement: attacker null, returning"); return; }
	switch (owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[target_h] == 0) { hb::logger::debug<log_channel::events>("armor_life_decrement: target null, returning"); return; }
		break;

	case hb::shared::owner_class::Npc:
		hb::logger::debug<log_channel::events>("armor_life_decrement: target is NPC, returning");
		return;
	default:
		hb::logger::debug<log_channel::events>("armor_life_decrement: unknown owner_type={}, returning", (int)owner_type);
		return;
	}

	hb::logger::debug<log_channel::events>("armor_life_decrement: passed all guards, reducing armor for target={}", target_h);

	temp = m_game->m_client_list[target_h]->m_item_equipment_status[to_int(EquipPos::Body)];
	if ((temp != -1) && (m_game->m_client_list[target_h]->m_item_list[temp] != 0)) {
		if (m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability > 0) {
			if (m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability < static_cast<uint16_t>(value))
				m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability = 0;
			else
				m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability -= value;
			m_game->send_notify_msg(0, target_h, Notify::CurDurability, temp, m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability, 0, 0);
		}
		if (m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability == 0) {
			m_game->send_notify_msg(0, target_h, Notify::ItemDurabilityEnd, m_game->m_client_list[target_h]->m_item_list[temp]->m_equip_pos, temp, 0, 0);
			m_game->m_item_manager->release_item_handler(target_h, temp, true);
		}
	}

	temp = m_game->m_client_list[target_h]->m_item_equipment_status[to_int(EquipPos::Leggings)];
	if ((temp != -1) && (m_game->m_client_list[target_h]->m_item_list[temp] != 0)) {
		if (m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability > 0) {
			if (m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability < static_cast<uint16_t>(value))
				m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability = 0;
			else
				m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability -= value;
			m_game->send_notify_msg(0, target_h, Notify::CurDurability, temp, m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability, 0, 0);
		}
		if (m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability == 0) {
			m_game->send_notify_msg(0, target_h, Notify::ItemDurabilityEnd, m_game->m_client_list[target_h]->m_item_list[temp]->m_equip_pos, temp, 0, 0);
			m_game->m_item_manager->release_item_handler(target_h, temp, true);
		}
	}

	temp = m_game->m_client_list[target_h]->m_item_equipment_status[to_int(EquipPos::Boots)];
	if ((temp != -1) && (m_game->m_client_list[target_h]->m_item_list[temp] != 0)) {
		if (m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability > 0) {
			if (m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability < static_cast<uint16_t>(value))
				m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability = 0;
			else
				m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability -= value;
			m_game->send_notify_msg(0, target_h, Notify::CurDurability, temp, m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability, 0, 0);
		}
		if (m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability == 0) {
			m_game->send_notify_msg(0, target_h, Notify::ItemDurabilityEnd, m_game->m_client_list[target_h]->m_item_list[temp]->m_equip_pos, temp, 0, 0);
			m_game->m_item_manager->release_item_handler(target_h, temp, true);
		}
	}

	temp = m_game->m_client_list[target_h]->m_item_equipment_status[to_int(EquipPos::Arms)];
	if ((temp != -1) && (m_game->m_client_list[target_h]->m_item_list[temp] != 0)) {
		if (m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability > 0) {
			if (m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability < static_cast<uint16_t>(value))
				m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability = 0;
			else
				m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability -= value;
			m_game->send_notify_msg(0, target_h, Notify::CurDurability, temp, m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability, 0, 0);
		}
		if (m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability == 0) {
			m_game->send_notify_msg(0, target_h, Notify::ItemDurabilityEnd, m_game->m_client_list[target_h]->m_item_list[temp]->m_equip_pos, temp, 0, 0);
			m_game->m_item_manager->release_item_handler(target_h, temp, true);
		}
	}

	temp = m_game->m_client_list[target_h]->m_item_equipment_status[to_int(EquipPos::Head)];
	if ((temp != -1) && (m_game->m_client_list[target_h]->m_item_list[temp] != 0)) {
		if (m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability > 0) {
			if (m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability < static_cast<uint16_t>(value))
				m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability = 0;
			else
				m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability -= value;
			m_game->send_notify_msg(0, target_h, Notify::CurDurability, temp, m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability, 0, 0);
		}
		if (m_game->m_client_list[target_h]->m_item_list[temp]->m_instance.cur_durability == 0) {
			m_game->send_notify_msg(0, target_h, Notify::ItemDurabilityEnd, m_game->m_client_list[target_h]->m_item_list[temp]->m_equip_pos, temp, 0, 0);
			m_game->m_item_manager->release_item_handler(target_h, temp, true);
		}
	}
}

bool CombatManager::pk_log(int action, int attacker_h, int victum_h, char* npc)
{
	char  txt[1024], temp1[120], temp2[120];

	std::memset(txt, 0, sizeof(txt));
	std::memset(temp1, 0, sizeof(temp1));
	std::memset(temp2, 0, sizeof(temp2));

	if (m_game->m_client_list[victum_h] == 0) return false;

	switch (action) {

	case PkLog::ReduceCriminal:
		std::snprintf(txt, sizeof(txt), "(%s) PC(%s)\tReduce\tCC(%d)\t%s(%d %d)\t", m_game->m_client_list[victum_h]->m_ip_address, m_game->m_client_list[victum_h]->m_char_name, m_game->m_client_list[victum_h]->m_player_kill_count,
			m_game->m_client_list[victum_h]->m_map_name, m_game->m_client_list[victum_h]->m_x, m_game->m_client_list[victum_h]->m_y);
		break;

	case PkLog::ByPlayer:
		if (m_game->m_client_list[attacker_h] == 0) return false;
		std::snprintf(txt, sizeof(txt), "(%s) PC(%s)\tKilled by PC\t \t%s(%d %d)\t(%s) PC(%s)", m_game->m_client_list[victum_h]->m_ip_address, m_game->m_client_list[victum_h]->m_char_name,
			m_game->m_client_list[victum_h]->m_map_name, m_game->m_client_list[victum_h]->m_x, m_game->m_client_list[victum_h]->m_y, m_game->m_client_list[attacker_h]->m_ip_address, m_game->m_client_list[attacker_h]->m_char_name);
		break;
	case PkLog::ByPk:
		if (m_game->m_client_list[attacker_h] == 0) return false;
		std::snprintf(txt, sizeof(txt), "(%s) PC(%s)\tKilled by PK\tCC(%d)\t%s(%d %d)\t(%s) PC(%s)", m_game->m_client_list[victum_h]->m_ip_address, m_game->m_client_list[victum_h]->m_char_name, m_game->m_client_list[attacker_h]->m_player_kill_count,
			m_game->m_client_list[victum_h]->m_map_name, m_game->m_client_list[victum_h]->m_x, m_game->m_client_list[victum_h]->m_y, m_game->m_client_list[attacker_h]->m_ip_address, m_game->m_client_list[attacker_h]->m_char_name);
		break;
	case PkLog::ByEnemy:
		if (m_game->m_client_list[attacker_h] == 0) return false;
		std::snprintf(txt, sizeof(txt), "(%s) PC(%s)\tKilled by Enemy\t \t%s(%d %d)\t(%s) PC(%s)", m_game->m_client_list[victum_h]->m_ip_address, m_game->m_client_list[victum_h]->m_char_name,
			m_game->m_client_list[victum_h]->m_map_name, m_game->m_client_list[victum_h]->m_x, m_game->m_client_list[victum_h]->m_y, m_game->m_client_list[attacker_h]->m_ip_address, m_game->m_client_list[attacker_h]->m_char_name);
		break;
	case PkLog::ByNpc:
		if (npc == 0) return false;
		std::snprintf(txt, sizeof(txt), "(%s) PC(%s)\tKilled by NPC\t \t%s(%d %d)\tNPC(%s)", m_game->m_client_list[victum_h]->m_ip_address, m_game->m_client_list[victum_h]->m_char_name,
			m_game->m_client_list[victum_h]->m_map_name, m_game->m_client_list[victum_h]->m_x, m_game->m_client_list[victum_h]->m_y, npc);
		break;
	case PkLog::ByOther:
		break;
	default:
		return false;
	}
	hb::logger::log<log_channel::pvp>("({}) PC({})\tKilled by Other\t \t{}({} {})\tUnknown", m_game->m_client_list[victum_h]->m_ip_address, m_game->m_client_list[victum_h]->m_char_name, m_game->m_client_list[victum_h]->m_map_name, m_game->m_client_list[victum_h]->m_x, m_game->m_client_list[victum_h]->m_y);
	return true;
}

bool CombatManager::calculate_durability_decrement(short target_h, short attacker_h, char attacker_type, char target_type, int armor_type)
{
	int down_value = 1, hammer_chance = 100, item_index;
	auto wc = weapon_class::none;

	if (m_game->m_client_list[target_h] == 0) return false;

	if (attacker_type == hb::shared::owner_class::Player) {
		if (attacker_h >= MaxClients) return false;
		if (m_game->m_client_list[attacker_h] == 0) return false;
		wc = m_game->m_client_list[attacker_h]->get_equipped_weapon_class();
		if ((target_type == hb::shared::owner_class::Player) && (m_game->m_client_list[target_h]->m_side != m_game->m_client_list[attacker_h]->m_side)) {
			switch (m_game->m_client_list[attacker_h]->m_using_weapon_skill) {
			case 14:
				if (wc == weapon_class::hammer) {
					item_index = m_game->m_client_list[attacker_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)];
					if ((item_index != -1) && (m_game->m_client_list[attacker_h]->m_item_list[item_index] != 0)) {
						if (m_game->m_client_list[attacker_h]->m_item_list[item_index]->m_id_num == 761) { // BattleHammer
							down_value = 30;
						}
						if (m_game->m_client_list[attacker_h]->m_item_list[item_index]->m_id_num == 762) { // GiantBattleHammer
							down_value = 35;
						}
						if (m_game->m_client_list[attacker_h]->m_item_list[item_index]->m_id_num == 843) { // BarbarianHammer
							down_value = 30;
						}
						if (m_game->m_client_list[attacker_h]->m_item_list[item_index]->m_id_num == 745) { // MasterBattleHammer
							down_value = 30;
						}
						break;
					}
				}
				else {
					down_value = 20;
				}
				break;
			case 10:
				down_value = 3;
				break;
			default:
				down_value = 1;
				break;
			}
		}
	}
	if (m_game->m_client_list[target_h]->m_is_special_ability_enabled) {
		switch (m_game->m_client_list[target_h]->m_special_ability_type) {
		case 52:
			down_value = 0;
			hammer_chance = 0;
			break;
		}
	}
	if (m_game->m_client_list[target_h]->m_item_list[armor_type]->m_instance.cur_durability > 0) {
		if (m_game->m_client_list[target_h]->m_item_list[armor_type]->m_instance.cur_durability < static_cast<uint16_t>(down_value))
			m_game->m_client_list[target_h]->m_item_list[armor_type]->m_instance.cur_durability = 0;
		else
			m_game->m_client_list[target_h]->m_item_list[armor_type]->m_instance.cur_durability -= down_value;
		m_game->send_notify_msg(0, target_h, Notify::CurDurability, armor_type, m_game->m_client_list[target_h]->m_item_list[armor_type]->m_instance.cur_durability, 0, 0);
	}
	if (m_game->m_client_list[target_h]->m_item_list[armor_type]->m_instance.cur_durability == 0) {
		m_game->m_client_list[target_h]->m_item_list[armor_type]->m_instance.cur_durability = 0;
		m_game->send_notify_msg(0, target_h, Notify::ItemDurabilityEnd, m_game->m_client_list[target_h]->m_item_list[armor_type]->m_equip_pos, armor_type, 0, 0);
		m_game->m_item_manager->release_item_handler(target_h, armor_type, true);
		return true;
	}
	if ((attacker_type == hb::shared::owner_class::Player) && (target_type == hb::shared::owner_class::Player) && (m_game->m_client_list[attacker_h]->m_using_weapon_skill == 14) && (hammer_chance == 100)) {
		if (m_game->m_client_list[target_h]->m_item_list[armor_type]->m_durability < 2000) {
			hammer_chance = hb::server::random_util::dice(6, (m_game->m_client_list[target_h]->m_item_list[armor_type]->m_durability - m_game->m_client_list[target_h]->m_item_list[armor_type]->m_instance.cur_durability));
		}
		else {
			hammer_chance = hb::server::random_util::dice(4, (m_game->m_client_list[target_h]->m_item_list[armor_type]->m_durability - m_game->m_client_list[target_h]->m_item_list[armor_type]->m_instance.cur_durability));
		}
		if (wc == weapon_class::hammer) {
			item_index = m_game->m_client_list[attacker_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)];
			if ((item_index != -1) && (m_game->m_client_list[attacker_h]->m_item_list[item_index] != 0)) {
				if (m_game->m_client_list[attacker_h]->m_item_list[item_index]->m_id_num == 761) { // BattleHammer
					hammer_chance -= hammer_chance >> 1;
				}
				if (m_game->m_client_list[attacker_h]->m_item_list[item_index]->m_id_num == 762) { // GiantBattleHammer
					hammer_chance = (((hammer_chance * 5) + 7) >> 3);
				}
				if (m_game->m_client_list[attacker_h]->m_item_list[item_index]->m_id_num == 843) { // BarbarianHammer
					hammer_chance = (((hammer_chance * 5) + 7) >> 3);
				}
				if (m_game->m_client_list[attacker_h]->m_item_list[item_index]->m_id_num == 745) { // MasterBattleHammer
					hammer_chance = (((hammer_chance * 5) + 7) >> 3);
				}
			}
			else {
				hammer_chance = ((hammer_chance + 3) >> 2);
			}
			switch (m_game->m_client_list[target_h]->m_item_list[armor_type]->m_id_num) {
			case 621:
			case 622:
				hammer_chance = 0;
				break;
			}
			if (m_game->m_client_list[target_h]->m_item_list[armor_type]->m_instance.cur_durability < hammer_chance) {
				m_game->m_item_manager->release_item_handler(target_h, armor_type, true);
				m_game->send_notify_msg(0, target_h, Notify::ItemReleased, m_game->m_client_list[target_h]->m_item_list[armor_type]->m_equip_pos, armor_type, 0, 0);
			}
		}
	}
	return true;
}

/// <summary>calculate_attack_effect's working state, shared by its stages: the 3.82 function's locals, unchanged.</summary>
struct CombatManager::attack_context
{
	short target_h;
	char target_type;
	short attacker_h;
	char attacker_type;
	int tdX, tdY, attack_mode;
	bool near_attack, is_dash, arrow_use;

	int    iAP_SM, iAP_L, attacker_hit_ratio, target_defense_ratio, dest_hit_ratio, result, iAP_Abs_Armor, iAP_Abs_Shield;
	char   attacker_name[hb::shared::limits::NpcNameLen], attacker_side, protect, crop_skill, farming_skill;
	direction attacker_dir, target_dir;
	short  weapon_index, attacker_weapon, dX, dY, sX, sY, atk_x, atk_y, tgt_x, tgt_y;
	uint32_t  time;
	weapon_class::weapon_class wc;
	double tmp1, tmp2, tmp3;
	bool   killed;
	bool   normal_missile_attack;
	bool   is_attacker_berserk;
	int    killed_dice, damage, exp, wep_life_off, side_condition, max_super_attack, weapon_skill, combo_bonus, temp;
	int    attacker_hp, move_damage, rep_damage;
	char   attacker_sa;
	int    attacker_s_avalue, hit_point;
	direction damage_move_dir;
	int    party_id, construction_point, war_contribution, tX, tY, dst1, dst2;
	short item_index;
	short skill_used;
};

uint32_t CombatManager::calculate_attack_effect(short target_h, char target_type, short attacker_h, char attacker_type, int tdX, int tdY, int attack_mode, bool near_attack, bool is_dash, bool arrow_use)
{
	attack_context c{target_h, target_type, attacker_h, attacker_type, tdX, tdY, attack_mode, near_attack, is_dash, arrow_use};

	c.time = GameClock::GetTimeMS();
	c.killed = false;
	c.exp = 0;
	c.party_id = 0;
	c.normal_missile_attack = false;
	std::memset(c.attacker_name, 0, sizeof(c.attacker_name));
	c.attacker_sa = 0;
	c.attacker_s_avalue = 0;
	c.wc = weapon_class::none;

	if (!attack_attacker(c)) return 0;

	if (!attack_target(c)) return 0;

	if (!attack_hit_chance(c)) return 0;

	attack_base_damage(c);

	c.result = hb::server::random_util::dice(1, 100);

	if (c.result <= c.dest_hit_ratio) {
		if (!attack_landed_bonuses(c)) return 0;

		switch (c.target_type) {
		case hb::shared::owner_class::Player:
			if (!attack_strike_player(c)) return 0;
			break;

		case hb::shared::owner_class::Npc:
			if (!attack_strike_npc(c)) return 0;
			break;
		}

		attack_wear_weapon(c);
	}
	else {
		hb::server::action::reactions().on_missed.emit({*m_game, {c.target_h, c.target_type}, {c.attacker_h, c.attacker_type}});
	}

	return c.exp;
}

/// <summary>Works out the attacker's base attack power and hit ratio from weapon, stats, items and modes, and breaks its invisibility.</summary>
/// <tags>attack power, hit ratio</tags>
bool CombatManager::attack_attacker(attack_context& c)
{
	switch (c.attacker_type) {
	case hb::shared::owner_class::Player:

		if (m_game->m_client_list[c.attacker_h] == 0) return false;
		if (!swing_admitted(c.attacker_h, c.target_type)) return false;
		reveal_swinger(c.attacker_h, c.target_h, c.target_type);

		c.iAP_SM = 0;
		c.iAP_L = 0;

		c.wc = m_game->m_client_list[c.attacker_h]->get_equipped_weapon_class();

		c.skill_used = m_game->m_client_list[c.attacker_h]->m_using_weapon_skill;
		if ((c.is_dash) && (m_game->m_client_list[c.attacker_h]->m_skill_mastery[c.skill_used] != 100) && (c.wc != weapon_class::axe)) {
			try
			{
				hb::logger::warn<log_channel::security>("Fullswing hack: IP={} player={}, dashing with weapon skill {}", m_game->m_client_list[c.attacker_h]->m_ip_address, m_game->m_client_list[c.attacker_h]->m_char_name, m_game->m_client_list[c.attacker_h]->m_skill_mastery[c.skill_used]);
				hb::server::forced_logout::begin(*m_game, c.attacker_h, hb::server::forced_logout::cause::own_fault);
			}
			catch (...)
			{

			}
			return false;
		}

		c.attacker_side = m_game->m_client_list[c.attacker_h]->m_side;

		if (c.wc == weapon_class::none) {
			c.iAP_SM = c.iAP_L = hb::server::random_util::dice(1, ((m_game->m_client_list[c.attacker_h]->m_str + m_game->m_client_list[c.attacker_h]->m_angelic_str) / 12));
			if (c.iAP_SM <= 0) c.iAP_SM = 1;
			if (c.iAP_L <= 0) c.iAP_L = 1;
			c.attacker_hit_ratio = m_game->m_client_list[c.attacker_h]->m_hit_ratio + m_game->m_client_list[c.attacker_h]->m_skill_mastery[5];
			m_game->m_client_list[c.attacker_h]->m_using_weapon_skill = 5;

		}
		else if (c.wc != weapon_class::bow) {
			c.iAP_SM = hb::server::random_util::dice(m_game->m_client_list[c.attacker_h]->m_attack_dice_throw_sm, m_game->m_client_list[c.attacker_h]->m_attack_dice_range_sm);
			c.iAP_L = hb::server::random_util::dice(m_game->m_client_list[c.attacker_h]->m_attack_dice_throw_l, m_game->m_client_list[c.attacker_h]->m_attack_dice_range_l);

			c.iAP_SM += m_game->m_client_list[c.attacker_h]->m_attack_bonus_sm;
			c.iAP_L += m_game->m_client_list[c.attacker_h]->m_attack_bonus_l;

			c.attacker_hit_ratio = m_game->m_client_list[c.attacker_h]->m_hit_ratio;

			c.tmp1 = (double)c.iAP_SM;
			c.tmp2 = (double)(m_game->m_client_list[c.attacker_h]->m_str + m_game->m_client_list[c.attacker_h]->m_angelic_str);

			c.tmp2 = c.tmp2 / 5.0f;
			c.tmp3 = c.tmp1 + (c.tmp1 * (c.tmp2 / 100.0f));
			c.iAP_SM = (int)(c.tmp3 + 0.5f);

			c.tmp1 = (double)c.iAP_L;
			c.tmp2 = (double)(m_game->m_client_list[c.attacker_h]->m_str + m_game->m_client_list[c.attacker_h]->m_angelic_str);

			c.tmp2 = c.tmp2 / 5.0f;
			c.tmp3 = c.tmp1 + (c.tmp1 * (c.tmp2 / 100.0f));
			c.iAP_L = (int)(c.tmp3 + 0.5f);
		}
		else if (c.wc == weapon_class::bow) {
			c.iAP_SM = hb::server::random_util::dice(m_game->m_client_list[c.attacker_h]->m_attack_dice_throw_sm, m_game->m_client_list[c.attacker_h]->m_attack_dice_range_sm);
			c.iAP_L = hb::server::random_util::dice(m_game->m_client_list[c.attacker_h]->m_attack_dice_throw_l, m_game->m_client_list[c.attacker_h]->m_attack_dice_range_l);

			c.iAP_SM += m_game->m_client_list[c.attacker_h]->m_attack_bonus_sm;
			c.iAP_L += m_game->m_client_list[c.attacker_h]->m_attack_bonus_l;

			c.attacker_hit_ratio = m_game->m_client_list[c.attacker_h]->m_hit_ratio;
			c.normal_missile_attack = true;

			c.iAP_SM += hb::server::random_util::dice(1, ((m_game->m_client_list[c.attacker_h]->m_str + m_game->m_client_list[c.attacker_h]->m_angelic_str) / 20));
			c.iAP_L += hb::server::random_util::dice(1, ((m_game->m_client_list[c.attacker_h]->m_str + m_game->m_client_list[c.attacker_h]->m_angelic_str) / 20));
		}

		c.attacker_hit_ratio += 50;
		if (c.iAP_SM <= 0) c.iAP_SM = 1;
		if (c.iAP_L <= 0) c.iAP_L = 1;

		if (m_game->m_client_list[c.attacker_h]->m_custom_item_value_attack != 0) {
			if ((m_game->m_client_list[c.attacker_h]->m_min_attack_power_sm != 0) && (c.iAP_SM < m_game->m_client_list[c.attacker_h]->m_min_attack_power_sm)) {
				c.iAP_SM = m_game->m_client_list[c.attacker_h]->m_min_attack_power_sm;
			}
			if ((m_game->m_client_list[c.attacker_h]->m_min_attack_power_l != 0) && (c.iAP_L < m_game->m_client_list[c.attacker_h]->m_min_attack_power_l)) {
				c.iAP_L = m_game->m_client_list[c.attacker_h]->m_min_attack_power_l;
			}
			if ((m_game->m_client_list[c.attacker_h]->m_max_attack_power_sm != 0) && (c.iAP_SM > m_game->m_client_list[c.attacker_h]->m_max_attack_power_sm)) {
				c.iAP_SM = m_game->m_client_list[c.attacker_h]->m_max_attack_power_sm;
			}
			if ((m_game->m_client_list[c.attacker_h]->m_max_attack_power_l != 0) && (c.iAP_L > m_game->m_client_list[c.attacker_h]->m_max_attack_power_l)) {
				c.iAP_L = m_game->m_client_list[c.attacker_h]->m_max_attack_power_l;
			}
		}

		if (m_game->m_client_list[c.attacker_h]->m_hero_armour_bonus == 1) {
			c.attacker_hit_ratio += 100;
			c.iAP_SM += 5;
			c.iAP_L += 5;
		}

		c.item_index = m_game->m_client_list[c.attacker_h]->m_item_equipment_status[to_int(EquipPos::RightHand)];
		if ((c.item_index != -1) && (m_game->m_client_list[c.attacker_h]->m_item_list[c.item_index] != 0)) {
			if ((m_game->m_client_list[c.attacker_h]->m_item_list[c.item_index]->m_id_num == 851) || // KlonessEsterk 
				(m_game->m_client_list[c.attacker_h]->m_item_list[c.item_index]->m_id_num == 863) || // KlonessWand(MS.20)
				(m_game->m_client_list[c.attacker_h]->m_item_list[c.item_index]->m_id_num == 864)) { // KlonessWand(MS.10) 
				if (m_game->m_client_list[c.attacker_h]->m_rating > 0) {
					c.rep_damage = m_game->m_client_list[c.attacker_h]->m_rating / 100;
					if (c.rep_damage < 5) c.rep_damage = 5;
					if (c.rep_damage > 15) c.rep_damage = 15;
					c.iAP_SM += c.rep_damage;
					c.iAP_L += c.rep_damage;
				}
				if (c.target_type == hb::shared::owner_class::Player) {
					if (m_game->m_client_list[c.target_h] == 0) return false;
					if (m_game->m_client_list[c.target_h]->m_rating < 0) {
						c.rep_damage = (abs(m_game->m_client_list[c.target_h]->m_rating) / 10);
						if (c.rep_damage > 10) c.rep_damage = 10;
						c.iAP_SM += c.rep_damage;
						c.iAP_L += c.rep_damage;
					}
				}
			}
		}

		c.item_index = m_game->m_client_list[c.attacker_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)];
		if ((c.item_index != -1) && (m_game->m_client_list[c.attacker_h]->m_item_list[c.item_index] != 0)) {
			if ((m_game->m_client_list[c.attacker_h]->m_item_list[c.item_index]->m_id_num == 847) &&
				(m_game->m_day_or_night == 2)) {
				c.iAP_SM += 4;
				c.iAP_L += 4;
			}
			if ((m_game->m_client_list[c.attacker_h]->m_item_list[c.item_index]->m_id_num == 848) &&
				(m_game->m_day_or_night == 1)) {
				c.iAP_SM += 4;
				c.iAP_L += 4;
			}
			if ((m_game->m_client_list[c.attacker_h]->m_item_list[c.item_index]->m_id_num == 849) || // KlonessBlade 
				(m_game->m_client_list[c.attacker_h]->m_item_list[c.item_index]->m_id_num == 850)) { // KlonessAxe
				if (m_game->m_client_list[c.attacker_h]->m_rating > 0) {
					c.rep_damage = m_game->m_client_list[c.attacker_h]->m_rating / 100;
					if (c.rep_damage < 5) c.rep_damage = 5;
					if (c.rep_damage > 15) c.rep_damage = 15;
					c.iAP_SM += c.rep_damage;
					c.iAP_L += c.rep_damage;
				}
				if (c.target_type == hb::shared::owner_class::Player) {
					if (m_game->m_client_list[c.target_h] == 0) return false;
					if (m_game->m_client_list[c.target_h]->m_rating < 0) {
						c.rep_damage = (abs(m_game->m_client_list[c.target_h]->m_rating) / 10);
						if (c.rep_damage > 10) c.rep_damage = 10;
						c.iAP_SM += c.rep_damage;
						c.iAP_L += c.rep_damage;
					}
				}
			}
		}

		c.item_index = m_game->m_client_list[c.attacker_h]->m_item_equipment_status[to_int(EquipPos::Neck)];
		if ((c.item_index != -1) && (m_game->m_client_list[c.attacker_h]->m_item_list[c.item_index] != 0)) {
			if (m_game->m_client_list[c.attacker_h]->m_item_list[c.item_index]->m_id_num == 859) { // NecklaceOfKloness  
				if (c.target_type == hb::shared::owner_class::Player) {
					if (m_game->m_client_list[c.target_h] == 0) return false;
					c.rep_damage = (abs(m_game->m_client_list[c.target_h]->m_rating) / 20);
					if (c.rep_damage > 5) c.rep_damage = 5;
					c.iAP_SM += c.rep_damage;
					c.iAP_L += c.rep_damage;
				}
			}
		}

		c.attacker_dir = m_game->m_client_list[c.attacker_h]->m_dir;
		strcpy(c.attacker_name, m_game->m_client_list[c.attacker_h]->m_char_name);

		if (m_game->m_client_list[c.attacker_h]->m_magic_effect_status[hb::shared::magic::Berserk] != 0)
			c.is_attacker_berserk = true;
		else c.is_attacker_berserk = false;

		if ((c.arrow_use != true) && (m_game->m_client_list[c.attacker_h]->m_super_attack_left > 0) && (c.attack_mode >= 20)) {

			c.tmp1 = (double)c.iAP_SM;
			c.tmp2 = (double)m_game->m_client_list[c.attacker_h]->m_level;
			c.tmp3 = c.tmp2 / 100.0f;
			c.tmp2 = c.tmp1 * c.tmp3;
			c.temp = (int)(c.tmp2 + 0.5f);
			c.iAP_SM += c.temp;

			c.tmp1 = (double)c.iAP_L;
			c.tmp2 = (double)m_game->m_client_list[c.attacker_h]->m_level;
			c.tmp3 = c.tmp2 / 100.0f;
			c.tmp2 = c.tmp1 * c.tmp3;
			c.temp = (int)(c.tmp2 + 0.5f);
			c.iAP_L += c.temp;

			switch (m_game->m_client_list[c.attacker_h]->m_using_weapon_skill) {
			case 5:  c.iAP_SM += (c.iAP_SM / 10); c.iAP_L += (c.iAP_L / 10); c.attacker_hit_ratio += 20; break; // Boxing
			case 6:  c.iAP_SM += (c.iAP_SM / 10); c.iAP_L += (c.iAP_L / 10); c.attacker_hit_ratio += 30; break; // Bow
			case 7:  c.iAP_SM += (c.iAP_SM / 10); c.iAP_L += (c.iAP_L / 10); c.attacker_hit_ratio += 40; break; // Dagger/SS
			case 8:  c.iAP_SM += (c.iAP_SM / 10); c.iAP_L += (c.iAP_L / 10); c.attacker_hit_ratio += 30; break; // Long Sword
			case 9:  c.iAP_SM += (c.iAP_SM / 7);  c.iAP_L += (c.iAP_L / 7);  c.attacker_hit_ratio += 30; break; // Fencing
			case 10: c.iAP_SM += (c.iAP_SM / 5);  c.iAP_L += (c.iAP_L / 5);                           break; // Axe
			case 14: c.iAP_SM += (c.iAP_SM / 5);  c.iAP_L += (c.iAP_L / 5);  c.attacker_hit_ratio += 20; break; // Hammer
			case 21: c.iAP_SM += (c.iAP_SM / 5);  c.iAP_L += (c.iAP_L / 5);  c.attacker_hit_ratio += 50; break; // Wand
			default: break;
			}
			c.attacker_hit_ratio += 100;
			c.attacker_hit_ratio += m_game->m_client_list[c.attacker_h]->m_custom_item_value_attack;
		}

		if (c.is_dash) {

			c.attacker_hit_ratio += 20;

			switch (m_game->m_client_list[c.attacker_h]->m_using_weapon_skill) {
			case 8:  c.iAP_SM += (c.iAP_SM / 10); c.iAP_L += (c.iAP_L / 10); break;
			case 10: c.iAP_SM += (c.iAP_SM / 5); c.iAP_L += (c.iAP_L / 5); break;
			case 14: c.iAP_SM += (c.iAP_SM / 5); c.iAP_L += (c.iAP_L / 5); break;
			default: break;
			}
		}

		c.attacker_hp = m_game->m_client_list[c.attacker_h]->m_hp;
		c.attacker_hit_ratio += m_game->m_client_list[c.attacker_h]->m_add_attack_ratio;

		c.atk_x = m_game->m_client_list[c.attacker_h]->m_x;
		c.atk_y = m_game->m_client_list[c.attacker_h]->m_y;
		c.party_id = m_game->m_client_list[c.attacker_h]->m_party_id;
		break;

	case hb::shared::owner_class::Npc:

		if (m_game->m_npc_list[c.attacker_h] == 0) return false;
		if (m_game->m_map_list[m_game->m_npc_list[c.attacker_h]->m_map_index]->m_is_attack_enabled == false) return false;

		if (m_game->m_npc_list[c.attacker_h]->m_status.invisibility) {
			m_game->m_status_effect_manager->set_invisibility_flag(c.attacker_h, hb::shared::owner_class::Npc, false);
			m_game->m_delay_event_manager->remove_from_delay_event_list(c.attacker_h, hb::shared::owner_class::Npc, hb::shared::magic::Invisibility);
			m_game->m_npc_list[c.attacker_h]->m_magic_effect_status[hb::shared::magic::Invisibility] = 0;
		}

		c.attacker_side = m_game->m_npc_list[c.attacker_h]->m_side;
		c.iAP_SM = 0;
		c.iAP_L = 0;

		int npc_min = m_game->m_npc_list[c.attacker_h]->m_min_damage;
		int npc_max = m_game->m_npc_list[c.attacker_h]->m_max_damage;
		if (npc_max > 0)
		{
			c.iAP_L = c.iAP_SM = npc_min + (rand() % (npc_max - npc_min + 1));
		}

		c.attacker_hit_ratio = m_game->m_npc_list[c.attacker_h]->m_hit_ratio;

		c.attacker_dir = m_game->m_npc_list[c.attacker_h]->m_dir;
		memcpy(c.attacker_name, m_game->m_npc_list[c.attacker_h]->m_npc_name, hb::shared::limits::NpcNameLen - 1);

		if (m_game->m_npc_list[c.attacker_h]->m_magic_effect_status[hb::shared::magic::Berserk] != 0)
			c.is_attacker_berserk = true;
		else c.is_attacker_berserk = false;

		c.attacker_hp = m_game->m_npc_list[c.attacker_h]->m_hp;
		c.attacker_sa = m_game->m_npc_list[c.attacker_h]->m_special_ability;

		c.atk_x = m_game->m_npc_list[c.attacker_h]->m_x;
		c.atk_y = m_game->m_npc_list[c.attacker_h]->m_y;
		break;
	}
	return true;
}

/// <summary>Checks whether the target can be hit here; crusade construction and farming swings end here.</summary>
/// <tags>crusade, farming</tags>
bool CombatManager::attack_target(attack_context& c)
{
	switch (c.target_type) {
	case hb::shared::owner_class::Player:

		if (m_game->m_client_list[c.target_h] == 0) return false;
		if (m_game->m_client_list[c.target_h]->m_is_killed) return false;
		if (hb::server::forced_logout::is_untouchable(*m_game, c.target_h, c.target_type)) return false;

		if (m_game->m_client_list[c.target_h]->m_is_gm_mode)
		{
			uint32_t now = GameClock::GetTimeMS();
			if (now - m_game->m_client_list[c.target_h]->m_last_gm_immune_notify_time > 2000)
			{
				m_game->m_client_list[c.target_h]->m_last_gm_immune_notify_time = now;
				hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.target_h, hb::shared::owner_class::Player, Type::Damage, Sentinel::DamageImmune, 0, 0);
			}
			return false;
		}

		if (m_game->m_client_list[c.target_h]->m_status.slate_invincible) return false;

		if ((c.attacker_type == hb::shared::owner_class::Player) && (m_game->m_is_crusade_mode == false) &&
			(m_game->m_client_list[c.target_h]->m_player_kill_count == 0) && (m_game->m_client_list[c.target_h]->m_is_player_civil)) return false;

		if ((c.attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.target_h]->m_is_neutral) &&
			(m_game->m_client_list[c.target_h]->m_player_kill_count == 0) && (m_game->m_client_list[c.target_h]->m_is_own_location)) return false;

		if ((m_game->m_client_list[c.target_h]->m_x != c.tdX) || (m_game->m_client_list[c.target_h]->m_y != c.tdY)) return false;

		if ((c.attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.attacker_h]->m_is_neutral)
			&& (m_game->m_client_list[c.target_h]->m_player_kill_count == 0)) return false;

		if ((m_game->m_client_list[c.target_h]->m_party_id != 0) && (c.party_id == m_game->m_client_list[c.target_h]->m_party_id)) return false;

		c.target_dir = m_game->m_client_list[c.target_h]->m_dir;
		c.target_defense_ratio = m_game->m_client_list[c.target_h]->m_defense_ratio;
		if ((c.attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.attacker_h]->m_is_safe_attack_mode)) {
			if (c.attacker_h == c.target_h) return false;
			c.side_condition = get_player_relationship_raw(c.attacker_h, c.target_h);
			if ((c.side_condition == 7) || (c.side_condition == 2) || (c.side_condition == 6)) {
				c.iAP_SM = c.iAP_SM / 2;
				c.iAP_L = c.iAP_L / 2;
			}
			else {
				if (m_game->m_map_list[m_game->m_client_list[c.attacker_h]->m_map_index]->m_is_fight_zone) {
					c.iAP_SM = c.iAP_SM / 2;
					c.iAP_L = c.iAP_L / 2;
				}
				else return false;
			}
		}

		c.target_defense_ratio += m_game->m_client_list[c.target_h]->m_add_defense_ratio;

		c.tgt_x = m_game->m_client_list[c.target_h]->m_x;
		c.tgt_y = m_game->m_client_list[c.target_h]->m_y;
		break;

	case hb::shared::owner_class::Npc:

		if (m_game->m_npc_list[c.target_h] == 0) return false;
		if (m_game->m_npc_list[c.target_h]->m_hp <= 0) return false;

		if ((m_game->m_npc_list[c.target_h]->m_x != c.tdX) || (m_game->m_npc_list[c.target_h]->m_y != c.tdY)) return false;

		c.target_dir = m_game->m_npc_list[c.target_h]->m_dir;
		c.target_defense_ratio = m_game->m_npc_list[c.target_h]->m_defense_ratio;

		if (c.attacker_type == hb::shared::owner_class::Player) {
			switch (m_game->m_npc_list[c.target_h]->m_type) {
			case 40:
			case 41:
				if ((m_game->m_client_list[c.attacker_h]->m_side == 0) || (m_game->m_npc_list[c.target_h]->m_side == m_game->m_client_list[c.attacker_h]->m_side)) return false;
				break;
			}

			if ((c.wc == weapon_class::axe) && (m_game->m_npc_list[c.target_h]->m_action_limit == 5) && (m_game->m_npc_list[c.target_h]->m_build_count > 0)) {
				if (m_game->m_client_list[c.attacker_h]->m_crusade_duty != 2) break;

				switch (m_game->m_npc_list[c.target_h]->m_type) {
				case 36:
				case 37:
				case 38:
				case 39:
					switch (m_game->m_npc_list[c.target_h]->m_build_count) {
					case 1:
						m_game->m_npc_list[c.target_h]->m_appearance.special_frame = 0;
						hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.target_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
						switch (m_game->m_npc_list[c.target_h]->m_type) {
						case 36: c.construction_point = 700; c.war_contribution = 700; break;
						case 37: c.construction_point = 700; c.war_contribution = 700; break;
						case 38: c.construction_point = 500; c.war_contribution = 500; break;
						case 39: c.construction_point = 500; c.war_contribution = 500; break;
						}

						m_game->m_client_list[c.attacker_h]->m_war_contribution += c.war_contribution;
						if (m_game->m_client_list[c.attacker_h]->m_war_contribution > m_game->m_max_war_contribution)
							m_game->m_client_list[c.attacker_h]->m_war_contribution = m_game->m_max_war_contribution;
						hb::logger::log("Construction complete, war contribution +{}", c.war_contribution);
						m_game->send_notify_msg(0, c.attacker_h, Notify::ConstructionPoint, m_game->m_client_list[c.attacker_h]->m_construction_point, m_game->m_client_list[c.attacker_h]->m_war_contribution, 0, 0);
						break;
					case 5:
						m_game->m_npc_list[c.target_h]->m_appearance.special_frame = 1;
						hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.target_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
						break;
					case 10:
						m_game->m_npc_list[c.target_h]->m_appearance.special_frame = 2;
						hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.target_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
						break;
					}
					break;
				}

				m_game->m_npc_list[c.target_h]->m_build_count--;
				if (m_game->m_npc_list[c.target_h]->m_build_count <= 0) {
					m_game->m_npc_list[c.target_h]->m_build_count = 0;
				}
				return false;
			}
			if ((c.wc == weapon_class::axe) && (m_game->m_npc_list[c.target_h]->m_crop_type != 0) && (m_game->m_npc_list[c.target_h]->m_action_limit == 5) && (m_game->m_npc_list[c.target_h]->m_build_count > 0)) {
				c.farming_skill = m_game->m_client_list[c.attacker_h]->m_skill_mastery[2];
				c.crop_skill = m_game->m_npc_list[c.target_h]->m_crop_skill;
				if (c.farming_skill < 20) return false;
				if (m_game->m_client_list[c.attacker_h]->m_level < 20) return false;
				switch (m_game->m_npc_list[c.target_h]->m_type) {
				case 64:
					switch (m_game->m_npc_list[c.target_h]->m_build_count) {
					case 1:
						m_game->m_npc_list[c.target_h]->m_appearance.special_frame = 3;
						hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.target_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
						m_game->m_skill_manager->calculate_ssn_skill_index(c.attacker_h, 2, c.farming_skill <= c.crop_skill + 10);
						m_game->m_status_effect_manager->check_farming_action(c.attacker_h, c.target_h, 1);
						if (m_game->m_entity_manager != NULL)
							m_game->m_entity_manager->delete_entity(c.target_h);
						return false;
					case 8:
						m_game->m_npc_list[c.target_h]->m_appearance.special_frame = 3;
						hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.target_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
						m_game->m_skill_manager->calculate_ssn_skill_index(c.attacker_h, 2, c.farming_skill <= c.crop_skill + 10);
						m_game->m_status_effect_manager->check_farming_action(c.attacker_h, c.target_h, 0);
						break;
					case 18:
						m_game->m_npc_list[c.target_h]->m_appearance.special_frame = 2;
						hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.target_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
						m_game->m_skill_manager->calculate_ssn_skill_index(c.attacker_h, 2, c.farming_skill <= c.crop_skill + 10);
						m_game->m_status_effect_manager->check_farming_action(c.attacker_h, c.target_h, 0);
						break;

					}
					break;
				}
				m_game->m_npc_list[c.target_h]->m_build_count--;
				if (m_game->m_npc_list[c.target_h]->m_build_count <= 0) {
					m_game->m_npc_list[c.target_h]->m_build_count = 0;
				}
				return false;
			}
		}

		c.tgt_x = m_game->m_npc_list[c.target_h]->m_x;
		c.tgt_y = m_game->m_npc_list[c.target_h]->m_y;
		break;
	}
	return true;
}

/// <summary>Works out the chance to hit from safe tiles, dexterity, weather, protection, arrows and defense.</summary>
/// <tags>hit chance, weather</tags>
bool CombatManager::attack_hit_chance(attack_context& c)
{
	if ((c.attacker_type == hb::shared::owner_class::Player) && (c.target_type == hb::shared::owner_class::Player)) {

		c.sX = m_game->m_client_list[c.attacker_h]->m_x;
		c.sY = m_game->m_client_list[c.attacker_h]->m_y;

		c.dX = m_game->m_client_list[c.target_h]->m_x;
		c.dY = m_game->m_client_list[c.target_h]->m_y;

		if (m_game->m_map_list[m_game->m_client_list[c.target_h]->m_map_index]->get_attribute(c.sX, c.sY, 0x00000006) != 0) return false;
		if (m_game->m_map_list[m_game->m_client_list[c.target_h]->m_map_index]->get_attribute(c.dX, c.dY, 0x00000006) != 0) return false;
	}

	if (c.attacker_type == hb::shared::owner_class::Player) {
		if ((m_game->m_client_list[c.attacker_h]->m_dex + m_game->m_client_list[c.attacker_h]->m_angelic_dex) > 50) {
			c.attacker_hit_ratio += ((m_game->m_client_list[c.attacker_h]->m_dex + m_game->m_client_list[c.attacker_h]->m_angelic_dex) - 50);
		}
	}

	if (c.wc == weapon_class::bow) {
		switch (m_game->m_map_list[m_game->m_client_list[c.attacker_h]->m_map_index]->m_weather_status) {
		case 0:	break;
		case 1:	c.attacker_hit_ratio -= (c.attacker_hit_ratio / 20); break;
		case 2:	c.attacker_hit_ratio -= (c.attacker_hit_ratio / 10); break;
		case 3:	c.attacker_hit_ratio -= (c.attacker_hit_ratio / 4);  break;
		}
	}

	if (c.attacker_hit_ratio < 0)   c.attacker_hit_ratio = 0;
	switch (c.target_type) {
	case hb::shared::owner_class::Player:
		c.protect = m_game->m_client_list[c.target_h]->m_magic_effect_status[hb::shared::magic::Protect];
		break;

	case hb::shared::owner_class::Npc:
		c.protect = m_game->m_npc_list[c.target_h]->m_magic_effect_status[hb::shared::magic::Protect];
		break;
	}

	if (c.attacker_type == hb::shared::owner_class::Player) {
		if (m_game->m_client_list[c.attacker_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)] != -1) {
			if (m_game->m_client_list[c.attacker_h]->m_item_list[m_game->m_client_list[c.attacker_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)]] == 0) {
				m_game->m_client_list[c.attacker_h]->m_is_item_equipped[m_game->m_client_list[c.attacker_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)]] = false;
				m_game->delete_client(c.attacker_h, true, true);
				return false;
			}

			if (m_game->m_client_list[c.attacker_h]->m_item_list[m_game->m_client_list[c.attacker_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)]]->get_item_effect_type() == ItemEffectType::AttackArrow) {
				if (m_game->m_client_list[c.attacker_h]->m_arrow_index == -1) {
					return false;
				}
				else {
					if (m_game->m_client_list[c.attacker_h]->m_item_list[m_game->m_client_list[c.attacker_h]->m_arrow_index] == 0)
						return false;

					int arrow_id_num = m_game->m_client_list[c.attacker_h]->m_item_list[m_game->m_client_list[c.attacker_h]->m_arrow_index]->m_id_num;

					if (c.arrow_use != true)
						m_game->m_client_list[c.attacker_h]->m_item_list[m_game->m_client_list[c.attacker_h]->m_arrow_index]->m_instance.count--;
					if (m_game->m_client_list[c.attacker_h]->m_item_list[m_game->m_client_list[c.attacker_h]->m_arrow_index]->m_instance.count <= 0) {

						m_game->m_item_manager->item_deplete_handler(c.attacker_h, m_game->m_client_list[c.attacker_h]->m_arrow_index, false);
						m_game->m_client_list[c.attacker_h]->m_arrow_index = m_game->m_item_manager->get_arrow_item_index(c.attacker_h);
					}
					else {
						m_game->send_notify_msg(0, c.attacker_h, Notify::set_item_count, m_game->m_client_list[c.attacker_h]->m_arrow_index, m_game->m_client_list[c.attacker_h]->m_item_list[m_game->m_client_list[c.attacker_h]->m_arrow_index]->m_instance.count, false, 0);
						hb::server::player_stats::calc_total_weight(*m_game, c.attacker_h);
					}

					// Poison arrows apply poison (same as weapon poison prefix, sa=61)
					if (arrow_id_num == hb::shared::item::ItemId::PoisonArrow)
					{
						c.attacker_sa = 61;
						c.attacker_s_avalue = 20;
					}
				}
				if (c.protect == 1) return false;
			}
			else {
				switch (c.protect) {
				case 3: c.target_defense_ratio += 40;  break;
				case 4: c.target_defense_ratio += 100; break;
				}
				if (c.target_defense_ratio < 0) c.target_defense_ratio = 1;
			}
		}
	}
	else {
		switch (c.protect) {
		case 1:
			switch (m_game->m_npc_list[c.attacker_h]->m_type) {
			case 54:
				if ((abs(c.tgt_x - m_game->m_npc_list[c.attacker_h]->m_x) >= 1) || (abs(c.tgt_y - m_game->m_npc_list[c.attacker_h]->m_y) >= 1)) return false;
			}
			break;
		case 3: c.target_defense_ratio += 40;  break;
		case 4: c.target_defense_ratio += 100; break;
		}
		if (c.target_defense_ratio < 0) c.target_defense_ratio = 1;
	}

	if (c.attacker_dir == c.target_dir) c.target_defense_ratio = c.target_defense_ratio / 2;
	if (c.target_defense_ratio < 1)   c.target_defense_ratio = 1;

	c.tmp1 = (double)(c.attacker_hit_ratio);
	c.tmp2 = (double)(c.target_defense_ratio);
	c.tmp3 = (c.tmp1 / c.tmp2) * 50.0f;
	c.dest_hit_ratio = (int)(c.tmp3);

	if (c.dest_hit_ratio < m_game->m_minimum_hit_ratio) c.dest_hit_ratio = m_game->m_minimum_hit_ratio;
	if (c.dest_hit_ratio > m_game->m_maximum_hit_ratio) c.dest_hit_ratio = m_game->m_maximum_hit_ratio;
	return true;
}

/// <summary>Works out the damage before the hit roll from berserk, added damage, near attack, the target's vitality dice and the floors.</summary>
/// <tags>damage, berserk</tags>
void CombatManager::attack_base_damage(attack_context& c)
{
	if ((c.is_attacker_berserk) && (c.attack_mode < 20)) {
		c.iAP_SM = c.iAP_SM * 2;
		c.iAP_L = c.iAP_L * 2;
	}

	if (c.attacker_type == hb::shared::owner_class::Player) {
		c.iAP_SM += m_game->m_client_list[c.attacker_h]->m_add_physical_damage;
		c.iAP_L += m_game->m_client_list[c.attacker_h]->m_add_physical_damage;
	}

	if (c.near_attack) {
		c.iAP_SM = c.iAP_SM / 2;
		c.iAP_L = c.iAP_L / 2;
	}

	if (c.target_type == hb::shared::owner_class::Player) {
		c.iAP_SM -= (hb::server::random_util::dice(1, m_game->m_client_list[c.target_h]->m_vit / 10) - 1);
		c.iAP_L -= (hb::server::random_util::dice(1, m_game->m_client_list[c.target_h]->m_vit / 10) - 1);
	}

	if (c.attacker_type == hb::shared::owner_class::Player) {
		if (c.iAP_SM <= 1) c.iAP_SM = 1;
		if (c.iAP_L <= 1) c.iAP_L = 1;
	}
	else {
		if (c.iAP_SM <= 0) c.iAP_SM = 0;
		if (c.iAP_L <= 0) c.iAP_L = 0;
	}
}

/// <summary>Applies the bonuses of a player's landed swing: hunger miss, combo, weapon specials, zone and crusade bonuses.</summary>
/// <tags>combo, hunger</tags>
bool CombatManager::attack_landed_bonuses(attack_context& c)
{
	if (c.attacker_type == hb::shared::owner_class::Player) {

		if (((m_game->m_client_list[c.attacker_h]->m_hunger_status <= 10) || (m_game->m_client_list[c.attacker_h]->m_sp <= 0)) && (hb::server::random_util::dice(1, 10) == 5)) return false;
		m_game->m_client_list[c.attacker_h]->m_combo_attack_count++;
		if (m_game->m_client_list[c.attacker_h]->m_combo_attack_count < 0) m_game->m_client_list[c.attacker_h]->m_combo_attack_count = 0;
		if (m_game->m_client_list[c.attacker_h]->m_combo_attack_count > 4) m_game->m_client_list[c.attacker_h]->m_combo_attack_count = 1;
		c.weapon_skill = get_weapon_skill_type(c.attacker_h);
		c.combo_bonus = get_combo_attack_bonus(c.weapon_skill, m_game->m_client_list[c.attacker_h]->m_combo_attack_count);

		if ((m_game->m_client_list[c.attacker_h]->m_combo_attack_count > 1) && (m_game->m_client_list[c.attacker_h]->m_add_combo_damage != 0))
			c.combo_bonus += m_game->m_client_list[c.attacker_h]->m_add_combo_damage;

		c.iAP_SM += c.combo_bonus;
		c.iAP_L += c.combo_bonus;

		switch (m_game->m_client_list[c.attacker_h]->m_special_weapon_effect_type) {
		case 0: break;
		case 1:
			if ((m_game->m_client_list[c.attacker_h]->m_super_attack_left > 0) && (c.attack_mode >= 20)) {
				c.iAP_SM += m_game->m_client_list[c.attacker_h]->m_special_weapon_effect_value * m_game->m_prefix_multiplier[1];
				c.iAP_L += m_game->m_client_list[c.attacker_h]->m_special_weapon_effect_value * m_game->m_prefix_multiplier[1];
			}
			break;

		case 2:
			c.attacker_sa = 61;
			c.attacker_s_avalue = m_game->m_client_list[c.attacker_h]->m_special_weapon_effect_value * m_game->m_prefix_multiplier[2];
			break;

		case 3:
			c.attacker_sa = 62;
			break;
		}

		if (m_game->m_map_list[m_game->m_client_list[c.attacker_h]->m_map_index]->m_is_fight_zone) {
			c.iAP_SM += c.iAP_SM / 3;
			c.iAP_L += c.iAP_L / 3;
		}

		if (m_game->m_war_manager->check_heldenian_map(c.attacker_h, m_game->m_bt_field_map_index, hb::shared::owner_class::Player) == 1) {
			c.iAP_SM += c.iAP_SM / 3;
			c.iAP_L += c.iAP_L / 3;
		}

		if ((c.target_type == hb::shared::owner_class::Player) && (m_game->m_is_crusade_mode) && (m_game->m_client_list[c.attacker_h]->m_crusade_duty == 1)) {
			if (m_game->m_client_list[c.attacker_h]->m_level <= 80) {
				c.iAP_SM += c.iAP_SM;
				c.iAP_L += c.iAP_L;
			}
			else if (m_game->m_client_list[c.attacker_h]->m_level <= 100) {
				c.iAP_SM += (c.iAP_SM * 7) / 10;
				c.iAP_L += (c.iAP_L * 7) / 10;
			}
			else {
				c.iAP_SM += c.iAP_SM / 3;
				c.iAP_L += c.iAP_L / 3;
			}
		}
	}
	return true;
}

/// <summary>Applies a landed hit to a player: absorption, special abilities, the lucky-effect save, armour wear, protection strip, poison, the HP change and its outcome.</summary>
/// <returns>False when the hit is refused because the target's last action is older than the lag protection interval.</returns>
/// <tags>damage, lucky effect, lag protection</tags>
bool CombatManager::attack_strike_player(attack_context& c)
{
	m_game->m_skill_manager->clear_skill_using_status(c.target_h);
	if ((c.time - m_game->m_client_list[c.target_h]->m_time) > (uint32_t)m_game->m_lag_protection_interval) {
		return false;
	}
	else {
		switch (c.attacker_sa) {
		case 62:
			if (m_game->m_client_list[c.target_h]->m_rating < 0) {
				c.temp = abs(m_game->m_client_list[c.target_h]->m_rating) / 10;
				if (c.temp > 10) c.temp = 10;
				c.iAP_SM += c.temp;
			}
			break;
		}

		attack_absorb_player(c);

		attack_attacker_ability(c);

		attack_target_ability(c);

		if ((m_game->m_client_list[c.target_h]->m_is_lucky_effect) &&
			(hb::server::random_util::dice(1, 10) == 5) && (m_game->m_client_list[c.target_h]->m_hp <= c.iAP_SM)) {
			c.iAP_SM = m_game->m_client_list[c.target_h]->m_hp - 1;
		}

		attack_wear_armor(c);

		attack_strip_protect_player(c);

		attack_poison_player(c);

		// The damage listeners stamp the damage time and interrupt a cast (reactions.cpp).
		health::apply_delta(*m_game, health::player(c.target_h), -c.iAP_SM, {c.attacker_h, c.attacker_type}, hp_cause::attack);
		attack_outcome_player(c);
	}
	return true;
}

/// <summary>Applies armour and shield absorption at the hit location, wearing the shield.</summary>
/// <tags>armour, shield, absorption</tags>
void CombatManager::attack_absorb_player(attack_context& c)
{
	c.iAP_Abs_Armor = 0;
	c.iAP_Abs_Shield = 0;
	c.temp = hb::server::random_util::dice(1, 10000);
	if ((c.temp >= 1) && (c.temp < 5000))           c.hit_point = 1;
	else if ((c.temp >= 5000) && (c.temp < 7500))   c.hit_point = 2;
	else if ((c.temp >= 7500) && (c.temp < 9000))   c.hit_point = 3;
	else if ((c.temp >= 9000) && (c.temp <= 10000)) c.hit_point = 4;

	switch (c.hit_point) {
	case 1:
		if (m_game->m_client_list[c.target_h]->m_damage_absorption_armor[to_int(EquipPos::Body)] > 0) {
			if (m_game->m_client_list[c.target_h]->m_damage_absorption_armor[to_int(EquipPos::Body)] >= hb::shared::item::magic_gem::absorption_cap)
				c.tmp1 = hb::shared::item::magic_gem::absorption_cap;
			else c.tmp1 = (double)m_game->m_client_list[c.target_h]->m_damage_absorption_armor[to_int(EquipPos::Body)];
			c.tmp2 = (double)c.iAP_SM;
			c.tmp3 = (c.tmp1 / 100.0f) * c.tmp2;
			c.iAP_Abs_Armor = (int)c.tmp3;
		}
		break;
	case 2:
		if ((m_game->m_client_list[c.target_h]->m_damage_absorption_armor[to_int(EquipPos::Leggings)] +
			m_game->m_client_list[c.target_h]->m_damage_absorption_armor[to_int(EquipPos::Boots)]) > 0) {
			if ((m_game->m_client_list[c.target_h]->m_damage_absorption_armor[to_int(EquipPos::Leggings)] +
				m_game->m_client_list[c.target_h]->m_damage_absorption_armor[to_int(EquipPos::Boots)]) >= hb::shared::item::magic_gem::absorption_cap)
				c.tmp1 = hb::shared::item::magic_gem::absorption_cap;
			else c.tmp1 = (double)(m_game->m_client_list[c.target_h]->m_damage_absorption_armor[to_int(EquipPos::Leggings)] + m_game->m_client_list[c.target_h]->m_damage_absorption_armor[to_int(EquipPos::Boots)]);
			c.tmp2 = (double)c.iAP_SM;
			c.tmp3 = (c.tmp1 / 100.0f) * c.tmp2;

			c.iAP_Abs_Armor = (int)c.tmp3;
		}
		break;

	case 3:
		if (m_game->m_client_list[c.target_h]->m_damage_absorption_armor[to_int(EquipPos::Arms)] > 0) {
			if (m_game->m_client_list[c.target_h]->m_damage_absorption_armor[to_int(EquipPos::Arms)] >= hb::shared::item::magic_gem::absorption_cap)
				c.tmp1 = hb::shared::item::magic_gem::absorption_cap;
			else c.tmp1 = (double)m_game->m_client_list[c.target_h]->m_damage_absorption_armor[to_int(EquipPos::Arms)];
			c.tmp2 = (double)c.iAP_SM;
			c.tmp3 = (c.tmp1 / 100.0f) * c.tmp2;

			c.iAP_Abs_Armor = (int)c.tmp3;
		}
		break;

	case 4:
		if (m_game->m_client_list[c.target_h]->m_damage_absorption_armor[to_int(EquipPos::Head)] > 0) {
			if (m_game->m_client_list[c.target_h]->m_damage_absorption_armor[to_int(EquipPos::Head)] >= hb::shared::item::magic_gem::absorption_cap)
				c.tmp1 = hb::shared::item::magic_gem::absorption_cap;
			else c.tmp1 = (double)m_game->m_client_list[c.target_h]->m_damage_absorption_armor[to_int(EquipPos::Head)];
			c.tmp2 = (double)c.iAP_SM;
			c.tmp3 = (c.tmp1 / 100.0f) * c.tmp2;

			c.iAP_Abs_Armor = (int)c.tmp3;
		}
		break;
	}

	if (m_game->m_client_list[c.target_h]->m_damage_absorption_shield > 0) {
		if (hb::server::random_util::dice(1, 100) <= (m_game->m_client_list[c.target_h]->m_skill_mastery[11])) {
			m_game->m_skill_manager->calculate_ssn_skill_index(c.target_h, 11, 1);
			if (m_game->m_client_list[c.target_h]->m_damage_absorption_shield >= 80)
				c.tmp1 = 80.0f;
			else c.tmp1 = (double)m_game->m_client_list[c.target_h]->m_damage_absorption_shield;
			c.tmp2 = (double)c.iAP_SM;
			c.tmp3 = (c.tmp1 / 100.0f) * c.tmp2;

			c.iAP_Abs_Shield = (int)c.tmp3;

			c.temp = m_game->m_client_list[c.target_h]->m_item_equipment_status[to_int(EquipPos::LeftHand)];
			if ((c.temp != -1) && (m_game->m_client_list[c.target_h]->m_item_list[c.temp] != 0)) {
				if (m_game->m_client_list[c.target_h]->m_item_list[c.temp]->m_instance.cur_durability > 0) {
					m_game->m_client_list[c.target_h]->m_item_list[c.temp]->m_instance.cur_durability--;
					m_game->send_notify_msg(0, c.target_h, Notify::CurDurability, c.temp, m_game->m_client_list[c.target_h]->m_item_list[c.temp]->m_instance.cur_durability, 0, 0);
				}
				if (m_game->m_client_list[c.target_h]->m_item_list[c.temp]->m_instance.cur_durability == 0) {
					m_game->send_notify_msg(0, c.target_h, Notify::ItemDurabilityEnd, m_game->m_client_list[c.target_h]->m_item_list[c.temp]->m_equip_pos, c.temp, 0, 0);
					m_game->m_item_manager->release_item_handler(c.target_h, c.temp, true);
				}
			}
		}
	}

	c.iAP_SM = c.iAP_SM - (c.iAP_Abs_Armor + c.iAP_Abs_Shield);
	if (c.iAP_SM < 0) c.iAP_SM = 0;
}

/// <summary>Applies the attacker's special ability to the struck player.</summary>
/// <tags>special ability</tags>
void CombatManager::attack_attacker_ability(attack_context& c)
{
	if ((c.attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.attacker_h] != 0) && (m_game->m_client_list[c.attacker_h]->m_is_special_ability_enabled)) {
		switch (m_game->m_client_list[c.attacker_h]->m_special_ability_type) {
		case 0: break;
		case 1:
			c.temp = (m_game->m_client_list[c.target_h]->m_hp / 2);
			if (c.temp > c.iAP_SM) c.iAP_SM = c.temp;
			if (c.iAP_SM <= 0) c.iAP_SM = 1;
			break;
		case 2: // Ice weapon (3.82: resistable, dir 0, ice attack ratio 50)
			if ((check_resisting_ice_success(static_cast<direction>(0), c.target_h, hb::shared::owner_class::Player, 50) == false) &&
				(m_game->m_client_list[c.target_h]->m_magic_effect_status[hb::shared::magic::Ice] == 0)) {
				m_game->m_client_list[c.target_h]->m_magic_effect_status[hb::shared::magic::Ice] = 1;
				m_game->m_status_effect_manager->set_ice_flag(c.target_h, hb::shared::owner_class::Player, true);
				m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::Ice, c.time + 30000,
					c.target_h, hb::shared::owner_class::Player, 0, 0, 0, 1, 0, 0);
				m_game->send_notify_msg(0, c.target_h, Notify::MagicEffectOn, hb::shared::magic::Ice, 1, 0, 0);
			}
			break;
		case 3:
			if (m_game->m_client_list[c.target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] == 0) {
				m_game->m_client_list[c.target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] = 2;
				m_game->m_delay_event_manager->register_delay_event(sdelay::Type::MagicRelease, hb::shared::magic::HoldObject, c.time + 10000,
					c.target_h, hb::shared::owner_class::Player, 0, 0, 0, 10, 0, 0);
				m_game->send_notify_msg(0, c.target_h, Notify::MagicEffectOn, hb::shared::magic::HoldObject, 10, 0, 0);
			}
			break;
		case 4:
			c.iAP_SM = (m_game->m_client_list[c.target_h]->m_hp);
			break;
		case 5:
			health::apply_delta(*m_game, health::player(c.attacker_h), c.iAP_SM, health::player(c.target_h), hp_cause::life_drain,
				{.max = hb::server::player_stats::get_max_hp(*m_game, c.attacker_h)});
			m_game->send_notify_msg(0, c.attacker_h, Notify::Hp, 0, 0, 0, 0);
			break;
		}
	}
}

/// <summary>Applies the struck player's defensive special ability.</summary>
/// <tags>special ability, defense</tags>
void CombatManager::attack_target_ability(attack_context& c)
{
	if ((c.attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.attacker_h] != 0) && (m_game->m_client_list[c.target_h]->m_is_special_ability_enabled)) {
		switch (m_game->m_client_list[c.target_h]->m_special_ability_type) {
		case 50:
			if (m_game->m_client_list[c.attacker_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)] != -1)
				c.weapon_index = m_game->m_client_list[c.attacker_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)];
			else c.weapon_index = m_game->m_client_list[c.attacker_h]->m_item_equipment_status[to_int(EquipPos::RightHand)];
			if (c.weapon_index != -1)	m_game->m_client_list[c.attacker_h]->m_item_list[c.weapon_index]->m_instance.cur_durability = 0;
			break;
		case 51:
			if (c.hit_point == m_game->m_client_list[c.target_h]->m_special_ability_equip_pos)
				c.iAP_SM = 0;
			break;
		case 52:
			c.iAP_SM = 0;
			break;
		}
	}
}

/// <summary>Wears the armour piece at the hit location.</summary>
/// <tags>armour, durability</tags>
void CombatManager::attack_wear_armor(attack_context& c)
{
	switch (c.hit_point) {
	case 1:
		c.temp = m_game->m_client_list[c.target_h]->m_item_equipment_status[to_int(EquipPos::Body)];
		if ((c.temp != -1) && (m_game->m_client_list[c.target_h]->m_item_list[c.temp] != 0)) {
			calculate_durability_decrement(c.target_h, c.attacker_h, c.attacker_type, c.target_type, c.temp);
		}
		break;

	case 2:
		c.temp = m_game->m_client_list[c.target_h]->m_item_equipment_status[to_int(EquipPos::Leggings)];
		if ((c.temp != -1) && (m_game->m_client_list[c.target_h]->m_item_list[c.temp] != 0)) {
			calculate_durability_decrement(c.target_h, c.attacker_h, c.attacker_type, c.target_type, c.temp);
		}
		else {
			c.temp = m_game->m_client_list[c.target_h]->m_item_equipment_status[to_int(EquipPos::Boots)];
			if ((c.temp != -1) && (m_game->m_client_list[c.target_h]->m_item_list[c.temp] != 0)) {
				calculate_durability_decrement(c.target_h, c.attacker_h, c.attacker_type, c.target_type, c.temp);
			}
		}
		break;

	case 3:
		c.temp = m_game->m_client_list[c.target_h]->m_item_equipment_status[to_int(EquipPos::Arms)];
		if ((c.temp != -1) && (m_game->m_client_list[c.target_h]->m_item_list[c.temp] != 0)) {
			calculate_durability_decrement(c.target_h, c.attacker_h, c.attacker_type, c.target_type, c.temp);
		}
		break;

	case 4:
		c.temp = m_game->m_client_list[c.target_h]->m_item_equipment_status[to_int(EquipPos::Head)];
		if ((c.temp != -1) && (m_game->m_client_list[c.target_h]->m_item_list[c.temp] != 0)) {
			calculate_durability_decrement(c.target_h, c.attacker_h, c.attacker_type, c.target_type, c.temp);
		}
		break;
	}
}

/// <summary>Strips the player's protection when the swing breaks armour.</summary>
/// <tags>armour break, protection</tags>
void CombatManager::attack_strip_protect_player(attack_context& c)
{
	if ((c.attacker_sa == 2) && (m_game->m_client_list[c.target_h]->m_magic_effect_status[hb::shared::magic::Protect] != 0)) {
		m_game->send_notify_msg(0, c.target_h, Notify::MagicEffectOff, hb::shared::magic::Protect, m_game->m_client_list[c.target_h]->m_magic_effect_status[hb::shared::magic::Protect], 0, 0);
		switch (m_game->m_client_list[c.target_h]->m_magic_effect_status[hb::shared::magic::Protect]) {
		case 1:
			m_game->m_status_effect_manager->set_protection_from_arrow_flag(c.target_h, hb::shared::owner_class::Player, false);
			break;
		case 2:
		case 5:
			m_game->m_status_effect_manager->set_magic_protection_flag(c.target_h, hb::shared::owner_class::Player, false);
			break;
		case 3:
		case 4:
			m_game->m_status_effect_manager->set_defense_shield_flag(c.target_h, hb::shared::owner_class::Player, false);
			break;
		}
		m_game->m_client_list[c.target_h]->m_magic_effect_status[hb::shared::magic::Protect] = 0;
		m_game->m_delay_event_manager->remove_from_delay_event_list(c.target_h, hb::shared::owner_class::Player, hb::shared::magic::Protect);
	}
}

/// <summary>Poisons the player when the swing poisons and the player fails to resist.</summary>
/// <tags>poison</tags>
void CombatManager::attack_poison_player(attack_context& c)
{
	if ((m_game->m_client_list[c.target_h]->m_is_poisoned == false) &&
		((c.attacker_sa == 5) || (c.attacker_sa == 6) || (c.attacker_sa == 61))) {
		if (check_resisting_poison_success(c.target_h, hb::shared::owner_class::Player) == false) {
			m_game->m_client_list[c.target_h]->m_is_poisoned = true;
			if (c.attacker_sa == 5)		m_game->m_client_list[c.target_h]->m_poison_level = 15;
			else if (c.attacker_sa == 6)  m_game->m_client_list[c.target_h]->m_poison_level = 40;
			else if (c.attacker_sa == 61) m_game->m_client_list[c.target_h]->m_poison_level = c.attacker_s_avalue;

			m_game->m_client_list[c.target_h]->m_poison_time = c.time;
			m_game->send_notify_msg(0, c.target_h, Notify::MagicEffectOn, hb::shared::magic::Poison, m_game->m_client_list[c.target_h]->m_poison_level, 0, 0);
			m_game->m_status_effect_manager->set_poison_flag(c.target_h, hb::shared::owner_class::Player, true);
		}
	}
}

/// <summary>After the HP change, either kills the player or runs the player's reaction to the hit.</summary>
/// <tags>kill, damage</tags>
void CombatManager::attack_outcome_player(attack_context& c)
{
	if (m_game->m_client_list[c.target_h]->m_hp <= 0) {
		if (c.attacker_type == hb::shared::owner_class::Player)
			analyze_criminal_action(c.attacker_h, m_game->m_client_list[c.target_h]->m_x, m_game->m_client_list[c.target_h]->m_y);
		client_killed_handler(c.target_h, c.attacker_h, c.attacker_type, c.iAP_SM);
		c.killed = true;
		c.killed_dice = m_game->m_client_list[c.target_h]->m_level;
	}
	else {
		if (c.iAP_SM > 0) {
			// Trans mana and charge critical already ran: the damaged listener grant_damage_charges (reactions.cpp).

			m_game->send_notify_msg(0, c.target_h, Notify::Hp, 0, 0, 0, 0);

			attack_flinch_player(c);

			attack_release_hold_player(c);

			attack_charge_super_player(c);
		}
	}
}

/// <summary>Knocks the struck player back (DamageMove) when the damage reaches 40 (60 in a fight zone), else sometimes broadcasts the flinch.</summary>
/// <tags>knockback, flinch, fight zone</tags>
void CombatManager::attack_flinch_player(attack_context& c)
{
	if (c.attacker_type == hb::shared::owner_class::Player)
		c.attacker_weapon = to_int(m_game->m_client_list[c.attacker_h]->get_equipped_weapon_class());
	else c.attacker_weapon = 1;

	if ((c.attacker_type == hb::shared::owner_class::Player) && (m_game->m_map_list[m_game->m_client_list[c.attacker_h]->m_map_index]->m_is_fight_zone))
		c.move_damage = 60;
	else c.move_damage = 40;

	if ((c.iAP_SM >= c.move_damage) && !(c.tgt_x == c.atk_x && c.tgt_y == c.atk_y)) {
		if (c.tgt_x == c.atk_x) {
			if (c.tgt_y > c.atk_y) c.damage_move_dir = direction::south;
			else if (c.tgt_y < c.atk_y) c.damage_move_dir = direction::north;
		}
		else if (c.tgt_x > c.atk_x) {
			if (c.tgt_y == c.atk_y)     c.damage_move_dir = direction::east;
			else if (c.tgt_y > c.atk_y) c.damage_move_dir = direction::southeast;
			else if (c.tgt_y < c.atk_y) c.damage_move_dir = direction::northeast;
		}
		else if (c.tgt_x < c.atk_x) {
			if (c.tgt_y == c.atk_y)     c.damage_move_dir = direction::west;
			else if (c.tgt_y > c.atk_y) c.damage_move_dir = direction::southwest;
			else if (c.tgt_y < c.atk_y) c.damage_move_dir = direction::northwest;
		}
		m_game->m_client_list[c.target_h]->m_last_damage = c.iAP_SM;

		m_game->send_notify_msg(0, c.target_h, Notify::DamageMove, c.damage_move_dir, c.iAP_SM, c.attacker_weapon, 0);
	}
	else {
		int prob;
		if (c.attacker_type == hb::shared::owner_class::Player) {
			switch (m_game->m_client_list[c.attacker_h]->m_using_weapon_skill) {
			case 6: prob = 3500; break;
			case 8: prob = 1000; break;
			case 9: prob = 2900; break;
			case 10: prob = 2500; break;
			case 14: prob = 2000; break;
			case 21: prob = 2000; break;
			default: prob = 1; break;
			}
		}
		else prob = 1;

		if (hb::server::random_util::dice(1, 10000) >= static_cast<uint32_t>(prob))
			hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.target_h, hb::shared::owner_class::Player, Type::Damage, c.iAP_SM, c.attacker_weapon, 0);
	}
}

/// <summary>A hit releases the hold magic effect on the struck player.</summary>
/// <tags>hold object, magic effect</tags>
void CombatManager::attack_release_hold_player(attack_context& c)
{
	if (m_game->m_client_list[c.target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] == 1) {
		m_game->send_notify_msg(0, c.target_h, Notify::MagicEffectOff, hb::shared::magic::HoldObject, m_game->m_client_list[c.target_h]->m_magic_effect_status[hb::shared::magic::HoldObject], 0, 0);
		m_game->m_client_list[c.target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] = 0;
		m_game->m_delay_event_manager->remove_from_delay_event_list(c.target_h, hb::shared::owner_class::Player, hb::shared::magic::HoldObject);
	}
}

/// <summary>Counts a hit toward the struck player's critical attack charges: every 15th hit adds one, up to level / 10.</summary>
/// <tags>critical attack, super attack</tags>
void CombatManager::attack_charge_super_player(attack_context& c)
{
	m_game->m_client_list[c.target_h]->m_super_attack_count++;
	if (m_game->m_client_list[c.target_h]->m_super_attack_count > 14) {
		m_game->m_client_list[c.target_h]->m_super_attack_count = 0;
		c.max_super_attack = (m_game->m_client_list[c.target_h]->m_level / 10);
		if (m_game->m_client_list[c.target_h]->m_super_attack_left < c.max_super_attack) m_game->m_client_list[c.target_h]->m_super_attack_left++;
		m_game->send_notify_msg(0, c.target_h, Notify::SuperAttackLeft, 0, 0, 0, 0);
	}
}

/// <summary>Applies a landed hit to an NPC: the admission check, its damage, the protection strip, the HP change (only for action limits 0, 3 and 5) and its outcome.</summary>
/// <tags>damage, action limit</tags>
bool CombatManager::attack_strike_npc(attack_context& c)
{
	if (!attack_admit_npc(c)) return false;

	attack_damage_npc(c);

	attack_strip_protect_npc(c);

	switch (m_game->m_npc_list[c.target_h]->m_action_limit) {
	case 0:
	case 3:
	case 5:
		health::apply_delta(*m_game, health::npc(c.target_h), -c.damage, {c.attacker_h, c.attacker_type}, hp_cause::attack);
		break;
	}

	if (!attack_outcome_npc(c)) return false;
	return true;
}

/// <summary>Decides whether the NPC takes the hit, by crusade sides, mana stock and action limit.</summary>
/// <tags>crusade, mana stock, npc</tags>
bool CombatManager::attack_admit_npc(attack_context& c)
{
	if (m_game->m_npc_list[c.target_h]->m_behavior == Behavior::Dead) return false;
	if (m_game->m_npc_list[c.target_h]->m_is_killed) return false;
	if (m_game->m_is_crusade_mode) {
		if (c.attacker_side == m_game->m_npc_list[c.target_h]->m_side) {
			switch (m_game->m_npc_list[c.target_h]->m_type) {
			case 40:
			case 41:
			case 43:
			case 44:
			case 45:
			case 46:
			case 47:
			case 51:
				return false;

			default: break;
			}
		}
		else {
			switch (m_game->m_npc_list[c.target_h]->m_type) {
			case 41:
				if (c.attacker_side != 0) {
					m_game->m_npc_list[c.target_h]->m_v1 += c.iAP_L;
					if (m_game->m_npc_list[c.target_h]->m_v1 > 500) {
						m_game->m_npc_list[c.target_h]->m_v1 = 0;
						m_game->m_npc_list[c.target_h]->m_mana_stock--;
						if (m_game->m_npc_list[c.target_h]->m_mana_stock <= 0) m_game->m_npc_list[c.target_h]->m_mana_stock = 0;
						hb::logger::log("Mana stock reduced: {}", m_game->m_npc_list[c.target_h]->m_mana_stock);
					}
				}
				break;
			}
		}
	}
	switch (m_game->m_npc_list[c.target_h]->m_action_limit) {
	case 1:
	case 2:
		return false;
	}
	return true;
}

/// <summary>Works out the NPC's damage from its size and its damage absorption.</summary>
/// <tags>damage, npc</tags>
void CombatManager::attack_damage_npc(attack_context& c)
{
	if (m_game->m_npc_list[c.target_h]->m_size == 0)
		c.damage = c.iAP_SM;
	else c.damage = c.iAP_L;

	if (m_game->m_npc_list[c.target_h]->m_abs_damage < 0) {
		c.tmp1 = (double)c.damage;
		c.tmp2 = (double)(abs(m_game->m_npc_list[c.target_h]->m_abs_damage)) / 100.0f;
		c.tmp3 = c.tmp1 * c.tmp2;
		c.tmp2 = c.tmp1 - c.tmp3;
		c.damage = (int)c.tmp2;
		if (c.damage < 0) c.damage = 1;
		else if ((m_game->m_npc_list[c.target_h]->m_type == 31) && (c.attacker_type == 1) && (m_game->m_client_list[c.attacker_h] != 0) && (m_game->m_client_list[c.attacker_h]->m_special_ability_type == 7))
			c.damage += hb::server::random_util::dice(3, 2);
	}
}

/// <summary>Strips the NPC's protection when the swing breaks armour.</summary>
/// <tags>armour break, npc</tags>
void CombatManager::attack_strip_protect_npc(attack_context& c)
{
	if ((c.attacker_sa == 2) && (m_game->m_npc_list[c.target_h]->m_magic_effect_status[hb::shared::magic::Protect] != 0)) {
		switch (m_game->m_npc_list[c.target_h]->m_magic_effect_status[hb::shared::magic::Protect]) {
		case 1:
			m_game->m_status_effect_manager->set_protection_from_arrow_flag(c.target_h, hb::shared::owner_class::Npc, false);
			break;
		case 2:
		case 5:
			m_game->m_status_effect_manager->set_magic_protection_flag(c.target_h, hb::shared::owner_class::Npc, false);
			break;
		case 3:
		case 4:
			m_game->m_status_effect_manager->set_defense_shield_flag(c.target_h, hb::shared::owner_class::Npc, false);
			break;
		}
		m_game->m_npc_list[c.target_h]->m_magic_effect_status[hb::shared::magic::Protect] = 0;
		m_game->m_delay_event_manager->remove_from_delay_event_list(c.target_h, hb::shared::owner_class::Npc, hb::shared::magic::Protect);
	}
}

/// <summary>After the HP change, either kills the NPC or runs the NPC's reaction to the hit.</summary>
/// <tags>kill, npc</tags>
bool CombatManager::attack_outcome_npc(attack_context& c)
{
	if (m_game->m_npc_list[c.target_h]->m_hp <= 0) {
		m_game->m_entity_manager->on_entity_killed(c.target_h, c.attacker_h, c.attacker_type, c.damage);
		c.killed = true;
		c.killed_dice = std::max(1, m_game->m_npc_list[c.target_h]->m_max_hp / 5);
	}
	else {
		// The NPC's counter-attack already ran: the hit listener npc_retaliate (reactions.cpp).

		if ((hb::server::random_util::dice(1, 3) == 2) && (m_game->m_npc_list[c.target_h]->m_action_limit == 0))
			m_game->m_npc_list[c.target_h]->m_time = c.time;

		if (!attack_flinch_npc(c)) return false;

		attack_release_hold_npc(c);

		attack_remaining_exp_npc(c);
	}
	return true;
}

/// <summary>Knocks back the NPCs that are pushed (energy sphere goal), else broadcasts the flinch.</summary>
/// <tags>knockback, energy sphere</tags>
bool CombatManager::attack_flinch_npc(attack_context& c)
{
	if (c.attacker_type == hb::shared::owner_class::Player)
		c.attacker_weapon = to_int(m_game->m_client_list[c.attacker_h]->get_equipped_weapon_class());
	else c.attacker_weapon = 1;

	if ((c.wc != weapon_class::bow) && (m_game->m_npc_list[c.target_h]->m_action_limit == 4)) {
		do {
			if (c.tgt_x == c.atk_x) {
				if (c.tgt_y == c.atk_y)     break;
				else if (c.tgt_y > c.atk_y) c.damage_move_dir = direction::south;
				else if (c.tgt_y < c.atk_y) c.damage_move_dir = direction::north;
			}
			else if (c.tgt_x > c.atk_x) {
				if (c.tgt_y == c.atk_y)     c.damage_move_dir = direction::east;
				else if (c.tgt_y > c.atk_y) c.damage_move_dir = direction::southeast;
				else if (c.tgt_y < c.atk_y) c.damage_move_dir = direction::northeast;
			}
			else if (c.tgt_x < c.atk_x) {
				if (c.tgt_y == c.atk_y)     c.damage_move_dir = direction::west;
				else if (c.tgt_y > c.atk_y) c.damage_move_dir = direction::southwest;
				else if (c.tgt_y < c.atk_y) c.damage_move_dir = direction::northwest;
			}

			c.dX = m_game->m_npc_list[c.target_h]->m_x + _tmp_cTmpDirX[c.damage_move_dir];
			c.dY = m_game->m_npc_list[c.target_h]->m_y + _tmp_cTmpDirY[c.damage_move_dir];

			if (m_game->m_map_list[m_game->m_npc_list[c.target_h]->m_map_index]->get_moveable(c.dX, c.dY, 0) == false) {
				c.damage_move_dir = static_cast<direction>(hb::server::random_util::dice(1, 8));
				c.dX = m_game->m_npc_list[c.target_h]->m_x + _tmp_cTmpDirX[c.damage_move_dir];
				c.dY = m_game->m_npc_list[c.target_h]->m_y + _tmp_cTmpDirY[c.damage_move_dir];

				if (m_game->m_map_list[m_game->m_npc_list[c.target_h]->m_map_index]->get_moveable(c.dX, c.dY, 0) == false) break;
			}

			hb::server::action::npc_knockback(*m_game, c.target_h, c.damage_move_dir);

			c.dX = m_game->m_npc_list[c.target_h]->m_x + _tmp_cTmpDirX[c.damage_move_dir];
			c.dY = m_game->m_npc_list[c.target_h]->m_y + _tmp_cTmpDirY[c.damage_move_dir];

			if (m_game->m_map_list[m_game->m_npc_list[c.target_h]->m_map_index]->get_moveable(c.dX, c.dY, 0) == false) {
				c.damage_move_dir = static_cast<direction>(hb::server::random_util::dice(1, 8));
				c.dX = m_game->m_npc_list[c.target_h]->m_x + _tmp_cTmpDirX[c.damage_move_dir];
				c.dY = m_game->m_npc_list[c.target_h]->m_y + _tmp_cTmpDirY[c.damage_move_dir];
				if (m_game->m_map_list[m_game->m_npc_list[c.target_h]->m_map_index]->get_moveable(c.dX, c.dY, 0) == false) break;
			}

			hb::server::action::npc_knockback(*m_game, c.target_h, c.damage_move_dir);

			if (m_game->m_war_manager->check_energy_sphere_destination(c.target_h, c.attacker_h, c.attacker_type)) {
				if (c.attacker_type == hb::shared::owner_class::Player) {
					c.exp = (m_game->m_npc_list[c.target_h]->m_exp / 3);
					if (m_game->m_npc_list[c.target_h]->m_no_die_remain_exp > 0)
						c.exp += m_game->m_npc_list[c.target_h]->m_no_die_remain_exp;

					if (m_game->m_client_list[c.attacker_h]->m_add_exp != 0) {
						c.tmp1 = (double)m_game->m_client_list[c.attacker_h]->m_add_exp;
						c.tmp2 = (double)c.exp;
						c.tmp3 = (c.tmp1 / 100.0f) * c.tmp2;
						c.exp += (int)c.tmp3;
					}

					if ((m_game->m_is_crusade_mode) && (c.exp > 10)) c.exp = 10;

					hb::server::player_progression::get_exp(*m_game, c.attacker_h, c.exp);

					if (m_game->m_entity_manager != NULL)
						m_game->m_entity_manager->delete_entity(c.target_h);
					return false;
				}
			}
		} while (false);
	}
	else {
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, c.target_h, hb::shared::owner_class::Npc, Type::Damage, c.damage, c.attacker_weapon, 0);
	}
	return true;
}

/// <summary>A hit releases the hold on the NPC, unless the held NPC resists.</summary>
/// <tags>hold, npc</tags>
void CombatManager::attack_release_hold_npc(attack_context& c)
{
	if (m_game->m_npc_list[c.target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] == 1) {
		m_game->m_npc_list[c.target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] = 0;
		m_game->m_delay_event_manager->remove_from_delay_event_list(c.target_h, hb::shared::owner_class::Npc, hb::shared::magic::HoldObject);
	}
	else if (m_game->m_npc_list[c.target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] == 2) {
		if (m_game->m_npc_list[c.target_h]->m_hold_resist > 0 && hb::server::random_util::dice(1, 100) <= static_cast<uint32_t>(m_game->m_npc_list[c.target_h]->m_hold_resist)) {
			m_game->m_npc_list[c.target_h]->m_magic_effect_status[hb::shared::magic::HoldObject] = 0;
			m_game->m_delay_event_manager->remove_from_delay_event_list(c.target_h, hb::shared::owner_class::Npc, hb::shared::magic::HoldObject);
		}
	}
}

/// <summary>Gives the attacker the experience of an NPC that pays it while still alive.</summary>
/// <tags>experience, npc</tags>
void CombatManager::attack_remaining_exp_npc(attack_context& c)
{
	if ((m_game->m_npc_list[c.target_h]->m_no_die_remain_exp > 0) && (m_game->m_npc_list[c.target_h]->m_is_summoned != true) &&
		(c.attacker_type == hb::shared::owner_class::Player) && (m_game->m_client_list[c.attacker_h] != 0)) {
		if (m_game->m_npc_list[c.target_h]->m_no_die_remain_exp > static_cast<uint32_t>(c.damage)) {
			c.exp = c.damage;
			m_game->m_npc_list[c.target_h]->m_no_die_remain_exp -= c.damage;
		}
		else {
			c.exp = m_game->m_npc_list[c.target_h]->m_no_die_remain_exp;
			m_game->m_npc_list[c.target_h]->m_no_die_remain_exp = 0;
		}

		if (m_game->m_client_list[c.attacker_h]->m_add_exp != 0) {
			c.tmp1 = (double)m_game->m_client_list[c.attacker_h]->m_add_exp;
			c.tmp2 = (double)c.exp;
			c.tmp3 = (c.tmp1 / 100.0f) * c.tmp2;
			c.exp += (int)c.tmp3;
		}

		if (m_game->m_is_crusade_mode) c.exp = c.exp / 3;

		if (m_game->m_client_list[c.attacker_h]->m_level > 100) {
			switch (m_game->m_npc_list[c.target_h]->m_type) {
			case 55:
			case 56:
				c.exp = 0;
				break;
			default: break;
			}
		}
	}
}

/// <summary>Wears the attacker's weapon and trains its skill.</summary>
/// <tags>weapon, durability, skill</tags>
void CombatManager::attack_wear_weapon(attack_context& c)
{
	if (c.attacker_type == hb::shared::owner_class::Player) {
		if (m_game->m_client_list[c.attacker_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)] != -1)
			c.weapon_index = m_game->m_client_list[c.attacker_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)];
		else c.weapon_index = m_game->m_client_list[c.attacker_h]->m_item_equipment_status[to_int(EquipPos::RightHand)];

		if ((c.weapon_index != -1) && (c.arrow_use != true)) {
			if ((m_game->m_client_list[c.attacker_h]->m_item_list[c.weapon_index] != 0) &&
				(m_game->m_client_list[c.attacker_h]->m_item_list[c.weapon_index]->m_id_num != 231)) {
				if (c.killed == false)
					m_game->m_item_manager->calculate_ssn_item_index(c.attacker_h, c.weapon_index, 1);
				else {
					if (m_game->m_client_list[c.attacker_h]->m_hp <= 3)
						m_game->m_item_manager->calculate_ssn_item_index(c.attacker_h, c.weapon_index, hb::server::random_util::dice(1, c.killed_dice) * 2);
					else m_game->m_item_manager->calculate_ssn_item_index(c.attacker_h, c.weapon_index, hb::server::random_util::dice(1, c.killed_dice));
				}
			}

			if ((m_game->m_client_list[c.attacker_h]->m_item_list[c.weapon_index] != 0) &&
				(m_game->m_client_list[c.attacker_h]->m_item_list[c.weapon_index]->m_durability != 0)) {
				c.wep_life_off = 1;
				if (c.wc != weapon_class::none && c.wc != weapon_class::bow) {
					switch (m_game->m_map_list[m_game->m_client_list[c.attacker_h]->m_map_index]->m_weather_status) {
					case 0:	break;
					case 1:	if (hb::server::random_util::dice(1, 3) == 1) c.wep_life_off++; break;
					case 2:	if (hb::server::random_util::dice(1, 2) == 1) c.wep_life_off += hb::server::random_util::dice(1, 2); break;
					case 3:	if (hb::server::random_util::dice(1, 2) == 1) c.wep_life_off += hb::server::random_util::dice(1, 3); break;
					}
				}

				if (m_game->m_client_list[c.attacker_h]->m_item_list[c.weapon_index]->m_instance.cur_durability < c.wep_life_off)
					m_game->m_client_list[c.attacker_h]->m_item_list[c.weapon_index]->m_instance.cur_durability = 0;
				else m_game->m_client_list[c.attacker_h]->m_item_list[c.weapon_index]->m_instance.cur_durability -= c.wep_life_off;

				m_game->send_notify_msg(0, c.attacker_h, Notify::CurDurability, c.weapon_index, m_game->m_client_list[c.attacker_h]->m_item_list[c.weapon_index]->m_instance.cur_durability, 0, 0);

				if (m_game->m_client_list[c.attacker_h]->m_item_list[c.weapon_index]->m_instance.cur_durability == 0) {
					m_game->send_notify_msg(0, c.attacker_h, Notify::ItemDurabilityEnd, m_game->m_client_list[c.attacker_h]->m_item_list[c.weapon_index]->m_equip_pos, c.weapon_index, 0, 0);
					m_game->m_item_manager->release_item_handler(c.attacker_h, c.weapon_index, true);
				}
			}
		}
		else {
			if (c.wc == weapon_class::none) {
				m_game->m_skill_manager->calculate_ssn_skill_index(c.attacker_h, 5, 1);
			}
		}
	}
}
