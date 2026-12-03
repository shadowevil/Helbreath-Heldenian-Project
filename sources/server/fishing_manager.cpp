#include "fishing_manager.h"
#include "client_draw_extent.h"
#include <cstdint>
#include <cstdlib>
#include "game.h"
#include "skill_manager.h"
#include "item_manager.h"
#include "dynamic_object_manager.h"
#include "packet/shared_packets.h"
#include "random_util.h"
#include "entity_stream.h"
#include "player_progression.h"

using namespace hb::shared::net;
using namespace hb::server::config;
namespace dynamic_object = hb::shared::dynamic_object;

FishingManager::FishingManager()
{
	init_arrays();
}

FishingManager::~FishingManager()
{
	cleanup_arrays();
}

void FishingManager::init_arrays()
{
	for (int i = 0; i < MaxFishs; i++)
		m_fish[i] = 0;
}

void FishingManager::cleanup_arrays()
{
	for (int i = 0; i < MaxFishs; i++)
		if (m_fish[i] != 0) {
			delete m_fish[i];
			m_fish[i] = 0;
		}
}

void FishingManager::send_fish_chance(int client_h, uint16_t chance)
{
	if (m_game->m_client_list[client_h] == nullptr) return;

	hb::net::PacketNotifyFishChance pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::FishChance;
	pkt.chance = chance;
	m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

void FishingManager::send_fish_canceled(int client_h, uint16_t reason)
{
	if (m_game->m_client_list[client_h] == nullptr) return;

	hb::net::PacketNotifyFishCanceled pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::FishCanceled;
	pkt.reason = reason;
	m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

void FishingManager::send_fish_success(int client_h)
{
	if (m_game->m_client_list[client_h] == nullptr) return;

	hb::net::PacketNotifySimpleShort pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::FishSuccess;
	pkt.value = 0;
	m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

void FishingManager::send_fish_fail(int client_h)
{
	if (m_game->m_client_list[client_h] == nullptr) return;

	hb::net::PacketNotifySimpleShort pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::FishFail;
	pkt.value = 0;
	m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

void FishingManager::send_event_fish_mode(int client_h, const CItem& fish_item)
{
	if (m_game->m_client_list[client_h] == nullptr) return;

	hb::net::PacketNotifyEventFishMode pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::EventFishMode;
	pkt.price = static_cast<uint16_t>(fish_item.m_sell_price / 2);
	pkt.item_id = fish_item.m_id_num;
	pkt.made_plus = static_cast<std::uint8_t>(fish_item.m_instance.made_plus());
	m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

int FishingManager::create_fish(char map_index, short sX, short sY, short type, CItem* item, int difficulty, uint32_t last_time)
{
	int dynamic_handle;

	if ((map_index < 0) || (map_index >= MaxMaps)) return 0;
	if (m_game->m_map_list[map_index] == 0) return 0;
	if (m_game->m_map_list[map_index]->get_is_water(sX, sY) == false) return 0;

	for(int i = 1; i < MaxFishs; i++)
		if (m_fish[i] == 0) {
			m_fish[i] = new class CFish(map_index, sX, sY, type, item, difficulty);
			if (m_fish[i] == 0) return 0;

			switch (item->m_id_num) {
			case 101:
			case 103:
			case 570:
			case 571:
			case 572:
			case 573:
			case 574:
			case 575:
			case 576:
			case 577:
				dynamic_handle = m_game->m_dynamic_object_manager->add_dynamic_object_list(i, 0, dynamic_object::Fish, map_index, sX, sY, last_time);
				break;
			default:
				dynamic_handle = m_game->m_dynamic_object_manager->add_dynamic_object_list(i, 0, dynamic_object::FishObject, map_index, sX, sY, last_time);
				break;
			}

			if (dynamic_handle == 0) {
				delete m_fish[i];
				m_fish[i] = 0;
				return 0;
			}
			m_fish[i]->m_dynamic_object_handle = dynamic_handle;
			m_game->m_map_list[map_index]->m_cur_fish++;

			return i;
		}

	return 0;
}


bool FishingManager::delete_fish(int handle, int del_mode)
{
	int iH;
	uint32_t time;

	if (m_fish[handle] == 0) return false;

	time = GameClock::GetTimeMS();

	iH = m_fish[handle]->m_dynamic_object_handle;

	if (m_game->m_dynamic_object_manager->m_dynamic_object_list[iH] != 0) {
		hb::server::entity_stream::send_dynamic_object_event(*m_game, MsgType::Reject, m_game->m_dynamic_object_manager->m_dynamic_object_list[iH]->m_map_index, m_game->m_dynamic_object_manager->m_dynamic_object_list[iH]->m_x, m_game->m_dynamic_object_manager->m_dynamic_object_list[iH]->m_y, m_game->m_dynamic_object_manager->m_dynamic_object_list[iH]->m_type, iH);
		m_game->m_map_list[m_game->m_dynamic_object_manager->m_dynamic_object_list[iH]->m_map_index]->set_dynamic_object(0, 0, m_game->m_dynamic_object_manager->m_dynamic_object_list[iH]->m_x, m_game->m_dynamic_object_manager->m_dynamic_object_list[iH]->m_y, time);
		m_game->m_map_list[m_game->m_dynamic_object_manager->m_dynamic_object_list[iH]->m_map_index]->m_cur_fish--;

		delete m_game->m_dynamic_object_manager->m_dynamic_object_list[iH];
		m_game->m_dynamic_object_manager->m_dynamic_object_list[iH] = 0;
	}

	for(int i = 1; i < MaxClients; i++) {
		if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_is_init_complete) &&
			(m_game->m_client_list[i]->m_allocated_fish == handle)) {
			send_fish_canceled(i, static_cast<uint16_t>(del_mode));
			m_game->m_skill_manager->clear_skill_using_status(i);
		}
	}

	delete m_fish[handle];
	m_fish[handle] = 0;

	return true;
}


int FishingManager::check_fish(int client_h, char map_index, short dX, short dY)
{

	short dist_x, dist_y;

	if (m_game->m_client_list[client_h] == 0) return 0;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return 0;

	if ((map_index < 0) || (map_index >= MaxMaps)) return 0;

	if (!hb::server::in_client_draw_extent(dX - m_game->m_client_list[client_h]->m_x, dY - m_game->m_client_list[client_h]->m_y)) return 0;

	for(int i = 1; i < MaxDynamicObjects; i++)
		if (m_game->m_dynamic_object_manager->m_dynamic_object_list[i] != 0) {
			dist_x = abs(m_game->m_dynamic_object_manager->m_dynamic_object_list[i]->m_x - dX);
			dist_y = abs(m_game->m_dynamic_object_manager->m_dynamic_object_list[i]->m_y - dY);

			if ((m_game->m_dynamic_object_manager->m_dynamic_object_list[i]->m_map_index == map_index) &&
				((m_game->m_dynamic_object_manager->m_dynamic_object_list[i]->m_type == dynamic_object::Fish) || (m_game->m_dynamic_object_manager->m_dynamic_object_list[i]->m_type == dynamic_object::FishObject)) &&
				(dist_x <= 2) && (dist_y <= 2)) {

				if (m_fish[m_game->m_dynamic_object_manager->m_dynamic_object_list[i]->m_owner] == 0) return 0;
				if (m_fish[m_game->m_dynamic_object_manager->m_dynamic_object_list[i]->m_owner]->m_engaging_count >= MaxEngagingFish) return 0;

				if (m_game->m_client_list[client_h]->m_allocated_fish != 0) return 0;
				if (m_game->m_client_list[client_h]->m_map_index != map_index) return 0;
				m_game->m_client_list[client_h]->m_allocated_fish = m_game->m_dynamic_object_manager->m_dynamic_object_list[i]->m_owner;
				m_game->m_client_list[client_h]->m_fish_chance = 1;
				m_game->m_client_list[client_h]->m_skill_using_status[1] = true;

				send_event_fish_mode(client_h, *m_fish[m_game->m_dynamic_object_manager->m_dynamic_object_list[i]->m_owner]->m_item);

				m_fish[m_game->m_dynamic_object_manager->m_dynamic_object_list[i]->m_owner]->m_engaging_count++;

				return i;
			}
		}

	return 0;
}

void FishingManager::fish_processor()
{
	int skill_level, result, change_value;

	for(int i = 1; i < MaxClients; i++) {
		if ((m_game->m_client_list[i] != 0) && (m_game->m_client_list[i]->m_is_init_complete) &&
			(m_game->m_client_list[i]->m_allocated_fish != 0)) {

			if (m_fish[m_game->m_client_list[i]->m_allocated_fish] == 0) break;

			skill_level = m_game->m_client_list[i]->m_skill_mastery[1];
			skill_level -= m_fish[m_game->m_client_list[i]->m_allocated_fish]->m_difficulty;
			if (skill_level <= 0) skill_level = 1;

			change_value = skill_level / 10;
			if (change_value <= 0) change_value = 1;
			change_value = hb::server::random_util::dice(1, change_value);

			result = hb::server::random_util::dice(1, 100);
			if (skill_level > result) {
				m_game->m_client_list[i]->m_fish_chance += change_value;
				if (m_game->m_client_list[i]->m_fish_chance > 99) m_game->m_client_list[i]->m_fish_chance = 99;

				send_fish_chance(i, static_cast<uint16_t>(m_game->m_client_list[i]->m_fish_chance));
			}
			else if (skill_level < result) {
				m_game->m_client_list[i]->m_fish_chance -= change_value;
				if (m_game->m_client_list[i]->m_fish_chance < 1) m_game->m_client_list[i]->m_fish_chance = 1;

				send_fish_chance(i, static_cast<uint16_t>(m_game->m_client_list[i]->m_fish_chance));
			}
		}
	}
}


void FishingManager::req_get_fish_this_time_handler(int client_h)
{
	int result, fish_h;
	CItem* item;

	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_is_init_complete == false) return;
	if (m_game->m_client_list[client_h]->m_allocated_fish == 0) return;
	if (m_fish[m_game->m_client_list[client_h]->m_allocated_fish] == 0) return;

	m_game->m_client_list[client_h]->m_skill_using_status[1] = false;

	result = hb::server::random_util::dice(1, 100);
	if (m_game->m_client_list[client_h]->m_fish_chance >= result) {

		hb::server::player_progression::get_exp(*m_game, client_h, hb::server::random_util::dice(m_fish[m_game->m_client_list[client_h]->m_allocated_fish]->m_difficulty, 5));
		m_game->m_skill_manager->calculate_ssn_skill_index(client_h, 1, m_fish[m_game->m_client_list[client_h]->m_allocated_fish]->m_difficulty);

		item = m_fish[m_game->m_client_list[client_h]->m_allocated_fish]->m_item;
		m_fish[m_game->m_client_list[client_h]->m_allocated_fish]->m_item = 0;

		m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->set_item(m_game->m_client_list[client_h]->m_x,
			m_game->m_client_list[client_h]->m_y,
			item);

		hb::server::entity_stream::send_ground_item_event(*m_game, CommonEvent::ItemDrop, m_game->m_client_list[client_h]->m_map_index,
			m_game->m_client_list[client_h]->m_x, m_game->m_client_list[client_h]->m_y, item);

		send_fish_success(client_h);
		fish_h = m_game->m_client_list[client_h]->m_allocated_fish;
		m_game->m_client_list[client_h]->m_allocated_fish = 0;

		delete_fish(fish_h, 1);
		return;
	}

	m_fish[m_game->m_client_list[client_h]->m_allocated_fish]->m_engaging_count--;
	send_fish_fail(client_h);

	m_game->m_client_list[client_h]->m_allocated_fish = 0;
}


void FishingManager::fish_generator()
{
	int iP, tX, tY, ret;
	uint32_t last_time;
	CItem* item;

	for(int i = 0; i < MaxMaps; i++) {
		if ((hb::server::random_util::dice(1, 10) == 5) && (m_game->m_map_list[i] != 0) &&
			(m_game->m_map_list[i]->m_cur_fish < m_game->m_map_list[i]->m_max_fish)) {

			iP = hb::server::random_util::dice(1, m_game->m_map_list[i]->m_total_fish_point) - 1;
			if ((m_game->m_map_list[i]->m_fish_point_list[iP].x == -1) || (m_game->m_map_list[i]->m_fish_point_list[iP].y == -1)) break;

			tX = m_game->m_map_list[i]->m_fish_point_list[iP].x + (hb::server::random_util::dice(1, 3) - 2);
			tY = m_game->m_map_list[i]->m_fish_point_list[iP].y + (hb::server::random_util::dice(1, 3) - 2);

			item = new CItem;
			if (item == 0) break;

			int item_id = 0; // a roll that names no item makes no catch
			int made_plus = 0;
			int difficulty = 0;
			switch (hb::server::random_util::dice(1, 9)) {
			case 1:   item_id = 570; difficulty = hb::server::random_util::dice(1, 10) + 20; break; // Red Carp
			case 2:   item_id = 571; difficulty = hb::server::random_util::dice(1, 5) + 10; break; // Green Carp
			case 3:   item_id = 572; difficulty = hb::server::random_util::dice(1, 10) + 1;  break; // Gold Carp
			case 4:   item_id = 573; difficulty = 1;  break; // Crucian Carp
			case 5:   item_id = 574; difficulty = hb::server::random_util::dice(1, 15) + 1;  break; // Blue Sea Bream
			case 6:   item_id = 576; difficulty = hb::server::random_util::dice(1, 18) + 1;  break; // Red Sea Bream
			case 7:   item_id = 575; difficulty = hb::server::random_util::dice(1, 12) + 1;  break; // Salmon
			case 8:   item_id = 577; difficulty = hb::server::random_util::dice(1, 10) + 1;  break; // Gray Mullet
			case 9:
				switch (hb::server::random_util::dice(1, 150)) {
				case 1:
				case 2:
				case 3:
					item_id = 390; // Power Green Potion
					difficulty = hb::server::random_util::dice(5, 4) + 30;
					break;

				case 10:
				case 11:
					item_id = 391; // Super Green Potion
					difficulty = hb::server::random_util::dice(5, 4) + 50;
					break;

				case 20:
					item_id = 1; // Dagger+2
					made_plus = 2;
					difficulty = hb::server::random_util::dice(5, 4) + 30;
					break;

				case 30:
					item_id = 17; // Long Sword+2
					made_plus = 2;
					difficulty = hb::server::random_util::dice(5, 4) + 40;
					break;

				case 40:
					item_id = 25; // Scimitar+2
					made_plus = 2;
					difficulty = hb::server::random_util::dice(5, 4) + 50;
					break;

				case 50:
					item_id = 34; // Rapier+2
					made_plus = 2;
					difficulty = hb::server::random_util::dice(5, 4) + 60;
					break;

				case 60:
					item_id = 54; // Flameberge+2
					made_plus = 2;
					difficulty = hb::server::random_util::dice(5, 4) + 60;
					break;

				case 70:
					item_id = 71; // War Axe+2
					made_plus = 2;
					difficulty = hb::server::random_util::dice(5, 4) + 50;
					break;

				case 90:
					item_id = 351; // Ruby
					difficulty = hb::server::random_util::dice(5, 4) + 40;
					break;

				case 95:
					item_id = 350; // Diamond
					difficulty = hb::server::random_util::dice(5, 4) + 40;
					break;
				}
				break;
			}
			last_time = (60000 * 10) + (hb::server::random_util::dice(1, 3) - 1) * (60000 * 10);

			if (item_id != 0 && m_game->m_item_manager->init_item_attr(item, item_id, made_plus)) {
				ret = create_fish(i, tX, tY, 1, item, difficulty, last_time);
			}
			else {
				delete item;
				item = 0;
			}
		}
	}
}


void FishingManager::release_fish_engagement(int client_h)
{
	if (m_game->m_client_list[client_h] == 0) return;
	if (m_game->m_client_list[client_h]->m_allocated_fish == 0) return;

	if (m_fish[m_game->m_client_list[client_h]->m_allocated_fish] != 0)
		m_fish[m_game->m_client_list[client_h]->m_allocated_fish]->m_engaging_count--;

	m_game->m_client_list[client_h]->m_allocated_fish = 0;
}
