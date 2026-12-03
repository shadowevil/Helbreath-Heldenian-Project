#include "status_effect_manager.h"
#include "game.h"
#include "item.h"
#include "item_manager.h"
#include "packet/shared_packets.h"
#include "object_id_range.h"
#include "random_util.h"
#include "entity_stream.h"
#include "player_progression.h"

using namespace hb::shared::net;
using namespace hb::shared::action;
using namespace hb::server::net;
using namespace hb::server::config;
namespace sock = hb::shared::net::socket;

void StatusEffectManager::set_hero_flag(short owner_h, char owner_type, bool status)
{
	switch (owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[owner_h] == 0) return;
		if (status)
			m_game->m_client_list[owner_h]->m_status.hero = true;
		else m_game->m_client_list[owner_h]->m_status.hero = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[owner_h] == 0) return;
		if (status)
			m_game->m_npc_list[owner_h]->m_status.hero = true;
		else m_game->m_npc_list[owner_h]->m_status.hero = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
		break;
	}
}

void StatusEffectManager::set_berserk_flag(short owner_h, char owner_type, bool status)
{
	switch (owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[owner_h] == 0) return;
		if (status)
			m_game->m_client_list[owner_h]->m_status.berserk = true;
		else m_game->m_client_list[owner_h]->m_status.berserk = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[owner_h] == 0) return;
		if (status)
			m_game->m_npc_list[owner_h]->m_status.berserk = true;
		else m_game->m_npc_list[owner_h]->m_status.berserk = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
		break;
	}
}

void StatusEffectManager::set_poison_flag(short owner_h, char owner_type, bool status)
{
	switch (owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[owner_h] == 0) return;
		if (status)
			m_game->m_client_list[owner_h]->m_status.poisoned = true;
		else m_game->m_client_list[owner_h]->m_status.poisoned = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[owner_h] == 0) return;
		if (status)
			m_game->m_npc_list[owner_h]->m_status.poisoned = true;
		else m_game->m_npc_list[owner_h]->m_status.poisoned = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
		break;
	}
}

void StatusEffectManager::set_defense_shield_flag(short owner_h, char owner_type, bool status)
{
	switch (owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[owner_h] == 0) return;
		if (status)
			m_game->m_client_list[owner_h]->m_status.defense_shield = true;
		else m_game->m_client_list[owner_h]->m_status.defense_shield = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[owner_h] == 0) return;
		if (status)
			m_game->m_npc_list[owner_h]->m_status.defense_shield = true;
		else m_game->m_npc_list[owner_h]->m_status.defense_shield = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
		break;
	}
}

void StatusEffectManager::set_magic_protection_flag(short owner_h, char owner_type, bool status)
{
	switch (owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[owner_h] == 0) return;
		if (status)
			m_game->m_client_list[owner_h]->m_status.magic_protection = true;
		else m_game->m_client_list[owner_h]->m_status.magic_protection = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[owner_h] == 0) return;
		if (status)
			m_game->m_npc_list[owner_h]->m_status.magic_protection = true;
		else m_game->m_npc_list[owner_h]->m_status.magic_protection = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
		break;
	}
}

void StatusEffectManager::set_protection_from_arrow_flag(short owner_h, char owner_type, bool status)
{
	switch (owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[owner_h] == 0) return;
		if (status)
			m_game->m_client_list[owner_h]->m_status.protection_from_arrow = true;
		else m_game->m_client_list[owner_h]->m_status.protection_from_arrow = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[owner_h] == 0) return;
		if (status)
			m_game->m_npc_list[owner_h]->m_status.protection_from_arrow = true;
		else m_game->m_npc_list[owner_h]->m_status.protection_from_arrow = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
		break;
	}
}

void StatusEffectManager::set_illusion_movement_flag(short owner_h, char owner_type, bool status)
{
	switch (owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[owner_h] == 0) return;
		if (status)
			m_game->m_client_list[owner_h]->m_status.illusion_movement = true;
		else m_game->m_client_list[owner_h]->m_status.illusion_movement = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
		break;
	}
}

void StatusEffectManager::set_illusion_flag(short owner_h, char owner_type, bool status)
{
	switch (owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[owner_h] == 0) return;
		if (status)
			m_game->m_client_list[owner_h]->m_status.illusion = true;
		else m_game->m_client_list[owner_h]->m_status.illusion = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[owner_h] == 0) return;
		if (status)
			m_game->m_npc_list[owner_h]->m_status.illusion = true;
		else m_game->m_npc_list[owner_h]->m_status.illusion = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
		break;
	}
}

void StatusEffectManager::set_ice_flag(short owner_h, char owner_type, bool status)
{
	switch (owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[owner_h] == 0) return;
		if (status)
			m_game->m_client_list[owner_h]->m_status.frozen = true;
		else m_game->m_client_list[owner_h]->m_status.frozen = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[owner_h] == 0) return;
		if (status)
			m_game->m_npc_list[owner_h]->m_status.frozen = true;
		else m_game->m_npc_list[owner_h]->m_status.frozen = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
		break;
	}
}

void StatusEffectManager::set_invisibility_flag(short owner_h, char owner_type, bool status)
{
	switch (owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[owner_h] == 0) return;
		if (status)
			m_game->m_client_list[owner_h]->m_status.invisibility = true;
		else m_game->m_client_list[owner_h]->m_status.invisibility = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[owner_h] == 0) return;
		if (status)
			m_game->m_npc_list[owner_h]->m_status.invisibility = true;
		else m_game->m_npc_list[owner_h]->m_status.invisibility = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
		break;
	}
}

void StatusEffectManager::set_inhibition_casting_flag(short owner_h, char owner_type, bool status)
{
	switch (owner_type) {
	case hb::shared::owner_class::Player:
		if (m_game->m_client_list[owner_h] == 0) return;
		if (status)
			m_game->m_client_list[owner_h]->m_status.inhibition_casting = true;
		else m_game->m_client_list[owner_h]->m_status.inhibition_casting = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
		break;

	case hb::shared::owner_class::Npc:
		if (m_game->m_npc_list[owner_h] == 0) return;
		if (status)
			m_game->m_npc_list[owner_h]->m_status.inhibition_casting = true;
		else m_game->m_npc_list[owner_h]->m_status.inhibition_casting = false;
		hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Npc, Type::NullAction, 0, 0, 0);
		break;
	}
}

void StatusEffectManager::set_angel_flag(short owner_h, char owner_type, int status, int temp)
{
	if (owner_type != hb::shared::owner_class::Player) return;
	if (m_game->m_client_list[owner_h] == 0) return;
	switch (status) {
	case 1: // STR Angel
		m_game->m_client_list[owner_h]->m_status.angel_str = true;
		break;
	case 2: // DEX Angel
		m_game->m_client_list[owner_h]->m_status.angel_dex = true;
		break;
	case 3: // INT Angel
		m_game->m_client_list[owner_h]->m_status.angel_int = true;
		break;
	case 4: // MAG Angel
		m_game->m_client_list[owner_h]->m_status.angel_mag = true;
		break;
	default:
	case 0: // Remove all Angels
		m_game->m_client_list[owner_h]->m_status.angel_percent = 0;
		m_game->m_client_list[owner_h]->m_status.angel_str = false;
		m_game->m_client_list[owner_h]->m_status.angel_dex = false;
		m_game->m_client_list[owner_h]->m_status.angel_int = false;
		m_game->m_client_list[owner_h]->m_status.angel_mag = false;
		break;
	}
	if (temp > 4)
	{
		int angelic_stars = (temp / 3) * (temp / 5);
		m_game->m_client_list[owner_h]->m_status.angel_percent = static_cast<uint8_t>(angelic_stars);
	}
	hb::server::entity_stream::send_event_to_near_client_type_a(*m_game, owner_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
}

void StatusEffectManager::check_farming_action(short attacker_h, short target_h, bool type)
{
	char crop_type;
	int item_id;
	CItem* item;

	item_id = 0;
	crop_type = 0;

	crop_type = m_game->m_npc_list[target_h]->m_crop_type;
	switch (crop_type) {
	case 1: hb::server::player_progression::get_exp(*m_game, attacker_h, hb::server::random_util::dice(3, 10)); item_id = 820; break; // WaterMelon
	case 2: hb::server::player_progression::get_exp(*m_game, attacker_h, hb::server::random_util::dice(3, 10)); item_id = 821; break; // Pumpkin
	case 3: hb::server::player_progression::get_exp(*m_game, attacker_h, hb::server::random_util::dice(4, 10)); item_id = 822; break; // Garlic
	case 4: hb::server::player_progression::get_exp(*m_game, attacker_h, hb::server::random_util::dice(4, 10)); item_id = 823; break; // Barley
	case 5: hb::server::player_progression::get_exp(*m_game, attacker_h, hb::server::random_util::dice(5, 10)); item_id = 824; break; // Carrot
	case 6: hb::server::player_progression::get_exp(*m_game, attacker_h, hb::server::random_util::dice(5, 10)); item_id = 825; break; // Radish
	case 7: hb::server::player_progression::get_exp(*m_game, attacker_h, hb::server::random_util::dice(6, 10)); item_id = 826; break; // Corn
	case 8: hb::server::player_progression::get_exp(*m_game, attacker_h, hb::server::random_util::dice(6, 10)); item_id = 827; break; // ChineseBellflower
	case 9: hb::server::player_progression::get_exp(*m_game, attacker_h, hb::server::random_util::dice(7, 10)); item_id = 828; break; // Melone
	case 10: hb::server::player_progression::get_exp(*m_game, attacker_h, hb::server::random_util::dice(7, 10)); item_id = 829; break; // Tommato
	case 11: hb::server::player_progression::get_exp(*m_game, attacker_h, hb::server::random_util::dice(8, 10)); item_id = 830; break; // Grapes
	case 12: hb::server::player_progression::get_exp(*m_game, attacker_h, hb::server::random_util::dice(8, 10)); item_id = 831; break; // BlueGrapes
	case 13: hb::server::player_progression::get_exp(*m_game, attacker_h, hb::server::random_util::dice(9, 10)); item_id = 832; break; // Mushroom
	default: hb::server::player_progression::get_exp(*m_game, attacker_h, hb::server::random_util::dice(10, 10)); item_id = 721; break; // Ginseng

	}

	item = new CItem;
	if (m_game->m_item_manager->init_item_attr(item, item_id) == false) {
		delete item;
	}
	if (type == 0) {
		m_game->m_map_list[m_game->m_client_list[attacker_h]->m_map_index]->set_item(m_game->m_client_list[attacker_h]->m_x, m_game->m_client_list[attacker_h]->m_y, item);
		hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::ItemDrop, m_game->m_client_list[attacker_h]->m_map_index,
			m_game->m_client_list[attacker_h]->m_x, m_game->m_client_list[attacker_h]->m_y, item);
	}
	else if (type == 1) {
		m_game->m_map_list[m_game->m_npc_list[target_h]->m_map_index]->set_item(m_game->m_npc_list[target_h]->m_x, m_game->m_npc_list[target_h]->m_y, item);
		hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::ItemDrop, m_game->m_npc_list[target_h]->m_map_index,
			m_game->m_npc_list[target_h]->m_x, m_game->m_npc_list[target_h]->m_y, item);
	}

}
