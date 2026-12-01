#include "quest_manager.h"
#include "game.h"
#include "packet_guard.h"
#include "item_manager.h"
#include "quest.h"
#include "item.h"
#include "owner_type.h"
#include "packet/shared_packets.h"
#include <cstdlib>
#include "random_util.h"
#include "teleport_handler.h"
#include "wire_text.h"

using namespace hb::shared::net;
using namespace hb::server::config;
namespace squest = hb::server::quest;

QuestManager::QuestManager()
{
	for (int i = 0; i < MaxQuestType; i++)
		m_quest_config_list[i] = 0;
}

QuestManager::~QuestManager()
{
	cleanup_arrays();
}

void QuestManager::init_arrays()
{
	for (int i = 0; i < MaxQuestType; i++)
		m_quest_config_list[i] = 0;
}

void QuestManager::cleanup_arrays()
{
	for (int i = 0; i < MaxQuestType; i++)
		if (m_quest_config_list[i] != 0) delete m_quest_config_list[i];
}

namespace hb::server::quest
{
	/// <summary>The talk code of an NPC type, the "who" the client once sent: 1-6 for the town officers and keepers, the type itself for the guard, unicorn and the quest NPCs. 0 for an NPC that does not talk.</summary>
	/// <tags>npc, talk, quest</tags>
	int npc_talk_code(short npc_type)
	{
		namespace owner = hb::shared::owner;
		switch (npc_type) {
		case owner::Kennedy:    return 1;
		case owner::ShopKeeper: return 2;
		case owner::Tom:        return 3;
		case owner::William:    return 4;
		case owner::Howard:     return 5;
		case owner::Gandalf:    return 6;
		case owner::Guard:
		case owner::Unicorn:
		case owner::McGaffin:
		case owner::Perry:
		case owner::Devlin:     return npc_type;
		default:                return 0;
		}
	}
} // namespace

void QuestManager::npc_talk_handler(int client_h, uint16_t npc_object_id)
{
	char reward_name[hb::shared::limits::ItemNameLen], target_name[hb::shared::limits::NpcNameLen];
	int res_mode, quest_num, quest_type, reward_type, reward_amount, contribution, iX, iY, range, target_type, target_count;

	quest_num = 0;
	std::memset(target_name, 0, sizeof(target_name));
	if (m_game->m_client_list[client_h] == 0) return;

	// The NPC is the one the client names, in view; what it says is read from its type (the client once claimed it).
	const int npc_h = hb::server::packet_guard::find_request_npc(*m_game, client_h, npc_object_id, true, "Npc talk");
	if (npc_h < 0) return;
	const int who = hb::server::quest::npc_talk_code(m_game->m_npc_list[npc_h]->m_type);
	if (who == 0) {
		hb::server::packet_guard::log_target_refusal(*m_game, client_h, "Npc talk", "npc does not talk", npc_object_id);
		return;
	}

	// Any talk ends the offer the last one made; only an offer made by this talk can be accepted
	m_game->m_client_list[client_h]->m_asked_quest = 0;

	switch (who) {
	case 1: break;
	case 2:	break;
	case 3:	break;
	case 4:
		quest_num = talk_to_npc_result_cityhall(client_h, &quest_type, &res_mode, &reward_type, &reward_amount, &contribution, target_name, &target_type, &target_count, &iX, &iY, &range);
		break;
	case 5: break;
	case 6:	break;
	case 32: break;
	case 21:
		quest_num = talk_to_npc_result_guard(client_h, &quest_type, &res_mode, &reward_type, &reward_amount, &contribution, target_name, &target_type, &target_count, &iX, &iY, &range);
		if (quest_num >= 1000) return;
		break;
	}

	std::memset(reward_name, 0, sizeof(reward_name));
	if (quest_num > 0) {
		if (reward_type > 1) {
			strcpy(reward_name, m_game->m_item_config_list[reward_type]->m_name);
		}
		else {
			switch (reward_type) {
			case -10: strcpy(reward_name, "���F-�"); break;
			}
		}

		m_game->m_client_list[client_h]->m_asked_quest = quest_num;
		m_game->m_client_list[client_h]->m_asked_quest_map_index = m_game->m_client_list[client_h]->m_map_index;
		m_game->m_client_list[client_h]->m_quest_reward_type = reward_type;
		m_game->m_client_list[client_h]->m_quest_reward_amount = reward_amount;

		m_game->send_notify_msg(0, client_h, Notify::NpcTalk, quest_type, res_mode, reward_amount, reward_name, contribution,
			target_type, target_count, iX, iY, range, target_name);
	}
	else {
		switch (quest_num) {
		case  0: m_game->send_notify_msg(0, client_h, Notify::NpcTalk, (who + 130), 0, 0, 0, 0); break;
		case -1:
		case -2:
		case -3:
		case -4: m_game->send_notify_msg(0, client_h, Notify::NpcTalk, abs(quest_num) + 100, 0, 0, 0, 0); break;
		case -5: break;
		}
	}
}

int QuestManager::talk_to_npc_result_cityhall(int client_h, int* quest_type, int* mode, int* reward_type, int* reward_amount, int* contribution, char* target_name, int* target_type, int* target_count, int* pX, int* pY, int* range)
{
	int quest, erase_req = 0;
	CItem* item;
	uint32_t exp;

	if (m_game->m_client_list[client_h] == 0) return 0;

	if (m_game->m_client_list[client_h]->m_quest != 0) {
		if (m_quest_config_list[m_game->m_client_list[client_h]->m_quest] == 0) return -4;
		else if (m_quest_config_list[m_game->m_client_list[client_h]->m_quest]->m_from == 4) {
			if (m_game->m_client_list[client_h]->m_is_quest_completed) {
				if ((m_game->m_client_list[client_h]->m_quest_reward_type > 0) &&
					(m_game->m_client_list[client_h]->m_quest_reward_type < hb::server::config::MaxItemTypes) &&
					(m_game->m_item_config_list[m_game->m_client_list[client_h]->m_quest_reward_type] != 0)) {
					item = new CItem;
					m_game->m_item_manager->init_item_attr(item, m_game->m_client_list[client_h]->m_quest_reward_type);
					item->m_instance.count = m_game->m_client_list[client_h]->m_quest_reward_amount;
					if (m_game->m_item_manager->check_item_receive_condition(client_h, item)) {
						m_game->m_item_manager->add_client_item_list(client_h, item, &erase_req);
						m_game->m_item_manager->send_item_notify_msg(client_h, Notify::ItemObtained, item, 0);
						if (erase_req == 1) delete item;

						const int contribution_change = m_quest_config_list[m_game->m_client_list[client_h]->m_quest]->m_contribution;
						m_game->m_client_list[client_h]->m_contribution += contribution_change;

						send_quest_prize(client_h, true, quest_reward_kind::item, m_game->m_client_list[client_h]->m_quest_reward_type,
							m_game->m_client_list[client_h]->m_quest_reward_amount, contribution_change);

						clear_quest_status(client_h);
						return -5;
					}
					else {
						delete item;
						m_game->m_item_manager->send_item_notify_msg(client_h, Notify::CannotCarryMoreItem, 0, 0);

						send_quest_prize(client_h, false, quest_reward_kind::item, m_game->m_client_list[client_h]->m_quest_reward_type,
							m_game->m_client_list[client_h]->m_quest_reward_amount, 0);

						return -5;
					}
				}
				else if (m_game->m_client_list[client_h]->m_quest_reward_type == -1) {
					const int contribution_change = m_quest_config_list[m_game->m_client_list[client_h]->m_quest]->m_contribution;
					m_game->m_client_list[client_h]->m_exp_stock += m_game->m_client_list[client_h]->m_quest_reward_amount;
					m_game->m_client_list[client_h]->m_contribution += contribution_change;

					send_quest_prize(client_h, true, quest_reward_kind::experience, 0,
						m_game->m_client_list[client_h]->m_quest_reward_amount, contribution_change);

					clear_quest_status(client_h);
					return -5;
				}
				else if (m_game->m_client_list[client_h]->m_quest_reward_type == -2) {
					exp = hb::server::random_util::dice(1, (10 * m_game->m_client_list[client_h]->m_level));
					exp = exp * m_game->m_client_list[client_h]->m_quest_reward_amount;

					const int contribution_change = m_quest_config_list[m_game->m_client_list[client_h]->m_quest]->m_contribution;
					m_game->m_client_list[client_h]->m_exp_stock += exp;
					m_game->m_client_list[client_h]->m_contribution += contribution_change;

					send_quest_prize(client_h, true, quest_reward_kind::experience, 0, static_cast<int>(exp), contribution_change);

					clear_quest_status(client_h);
					return -5;
				}
				else {
					const int contribution_change = m_quest_config_list[m_game->m_client_list[client_h]->m_quest]->m_contribution;
					m_game->m_client_list[client_h]->m_contribution += contribution_change;

					send_quest_prize(client_h, true, quest_reward_kind::none, 0, 0, contribution_change);

					clear_quest_status(client_h);
					return -5;
				}
			}
			else return -1;
		}

		return -4;
	}

	const int block = offer_block(client_h);
	if (block != 0) return block;

	quest = search_for_quest(client_h, 4, quest_type, mode, reward_type, reward_amount, contribution, target_name, target_type, target_count, pX, pY, range);
	if (quest <= 0) return -4;

	return quest;
}


int QuestManager::talk_to_npc_result_guard(int client_h, int* quest_type, int* mode, int* reward_type, int* reward_amount, int* contribution, char* target_name, int* target_type, int* target_count, int* pX, int* pY, int* range)
{
	if (m_game->m_client_list[client_h] == 0) return 0;

	if (memcmp(m_game->m_client_list[client_h]->m_location, "are", 3) == 0) {
		if (memcmp(m_game->m_client_list[client_h]->m_map_name, "aresden", 7) == 0) {
			m_game->send_notify_msg(0, client_h, Notify::NpcTalk, (200), 0, 0, 0, 0);
			return 1000;
		}
		else
			if (memcmp(m_game->m_client_list[client_h]->m_map_name, "elv", 3) == 0) {
				m_game->send_notify_msg(0, client_h, Notify::NpcTalk, (201), 0, 0, 0, 0);
				return 1001;
			}
	}
	else
		if (memcmp(m_game->m_client_list[client_h]->m_location, "elv", 3) == 0) {
			if (memcmp(m_game->m_client_list[client_h]->m_map_name, "aresden", 7) == 0) {
				m_game->send_notify_msg(0, client_h, Notify::NpcTalk, (202), 0, 0, 0, 0);
				return 1002;
			}
			else
				if (memcmp(m_game->m_client_list[client_h]->m_map_name, "elv", 3) == 0) {
					m_game->send_notify_msg(0, client_h, Notify::NpcTalk, (203), 0, 0, 0, 0);
					return 1003;
				}
		}
		else
			if (memcmp(m_game->m_client_list[client_h]->m_location, "NONE", 4) == 0) {
				if (memcmp(m_game->m_client_list[client_h]->m_map_name, "aresden", 7) == 0) {
					m_game->send_notify_msg(0, client_h, Notify::NpcTalk, (204), 0, 0, 0, 0);
					return 1004;
				}
				else
					if (memcmp(m_game->m_client_list[client_h]->m_map_name, "elvine", 6) == 0) {
						m_game->send_notify_msg(0, client_h, Notify::NpcTalk, (205), 0, 0, 0, 0);
						return 1005;
					}
					else
						if (memcmp(m_game->m_client_list[client_h]->m_map_name, "default", 7) == 0) {
							m_game->send_notify_msg(0, client_h, Notify::NpcTalk, (206), 0, 0, 0, 0);
							return 1006;
						}
			}

	return 0;
}


bool QuestManager::is_offerable(int client_h, int quest_index, int who) const
{
	if (quest_index <= 0 || quest_index >= MaxQuestType) return false;
	const CQuest* quest = m_quest_config_list[quest_index];
	const CClient& client = *m_game->m_client_list[client_h];
	if (quest == 0) return false;

	if (quest->m_from != who) return false;
	if (quest->m_side != client.m_side) return false;
	if (quest->m_min_level > client.m_level) return false;
	if (quest->m_max_level < client.m_level) return false;
	if (quest->m_req_contribution > client.m_contribution) return false;

	if (quest->m_required_skill_num != -1) {
		if (client.m_skill_mastery[quest->m_required_skill_num] < quest->m_required_skill_level) return false;
	}

	if ((m_game->m_is_crusade_mode) && (quest->m_assign_type != 1)) return false;
	if ((m_game->m_is_crusade_mode == false) && (quest->m_assign_type == 1)) return false;

	return quest->m_contribution_limit >= client.m_contribution;
}

int QuestManager::offer_block(int client_h) const
{
	const CClient& client = *m_game->m_client_list[client_h];
	if (memcmp(client.m_location, m_game->m_map_list[client.m_map_index]->m_location_name, 10) != 0) return -2;
	if (client.m_player_kill_count > 0) return -3;
	return 0;
}

int QuestManager::search_for_quest(int client_h, int who, int* quest_type, int* mode, int* reward_type, int* reward_amount, int* contribution, char* target_name, int* target_type, int* target_count, int* pX, int* pY, int* range)
{
	int quest_list[MaxQuestType], index, quest, reward, quest_index;

	if (m_game->m_client_list[client_h] == 0) return -1;

	index = 0;
	for(int i = 0; i < MaxQuestType; i++)
		quest_list[i] = -1;

	for(int i = 1; i < MaxQuestType; i++)
		if (is_offerable(client_h, i, who)) {
			quest_list[index] = i;
			index++;
		}

	if (index == 0) return -1;
	quest = (hb::server::random_util::dice(1, index)) - 1;
	quest_index = quest_list[quest];
	reward = hb::server::random_util::dice(1, 3);
	*mode = m_quest_config_list[quest_index]->m_response_mode;
	*reward_type = m_quest_config_list[quest_index]->m_reward_type[reward];
	*reward_amount = m_quest_config_list[quest_index]->m_reward_amount[reward];
	*contribution = m_quest_config_list[quest_index]->m_contribution;

	strcpy(target_name, m_quest_config_list[quest_index]->m_target_name);
	*pX = m_quest_config_list[quest_index]->m_x;
	*pY = m_quest_config_list[quest_index]->m_y;
	*range = m_quest_config_list[quest_index]->m_range;

	*target_type = m_quest_config_list[quest_index]->m_target_config_id;
	*target_count = m_quest_config_list[quest_index]->m_max_count;
	*quest_type = m_quest_config_list[quest_index]->m_type;

	return quest_index;
}

void QuestManager::quest_accepted_handler(int client_h)
{
	int index;

	if (m_game->m_client_list[client_h] == 0) return;

	// An offer is accepted once: it is taken here whatever the outcome, so a second accept finds none. It holds
	// at any distance from the officer (d-100: no limit may reach honest play), but only on the map it was made on
	// and while the talk's own tests and the search limits still pass.
	CClient& client = *m_game->m_client_list[client_h];
	const int asked_quest = client.m_asked_quest;
	const int asked_map_index = client.m_asked_quest_map_index;
	client.m_asked_quest = 0;
	client.m_asked_quest_map_index = -1;

	if (asked_quest <= 0 || asked_quest >= MaxQuestType || m_quest_config_list[asked_quest] == 0) return;

	if (client.m_quest != 0 || client.m_map_index != asked_map_index || offer_block(client_h) != 0 || !is_offerable(client_h, asked_quest, 4)) {
		m_game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "That quest is no longer on offer; ask the officer again.");
		return;
	}

	if (m_quest_config_list[asked_quest]->m_assign_type == 1) {
		switch (m_quest_config_list[asked_quest]->m_type) {
		case 10:
			// The quest is spent only by a teleport that can happen: not a death, a logout, the recall ban or a map that is missing
			if (!hb::server::teleport_handler::can_teleport_to(*m_game, client_h, hb::server::wire_text(m_quest_config_list[asked_quest]->m_target_name))) {
				m_game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "That destination is not available.");
				return;
			}
			clear_quest_status(client_h);
			hb::server::teleport_handler::request_teleport_handler(*m_game, client_h, "2   ", m_quest_config_list[asked_quest]->m_target_name,
				m_quest_config_list[asked_quest]->m_x, m_quest_config_list[asked_quest]->m_y);
			return;
		}
	}

	m_game->m_client_list[client_h]->m_quest = asked_quest;
	index = m_game->m_client_list[client_h]->m_quest;
	m_game->m_client_list[client_h]->m_quest_id = m_quest_config_list[index]->m_quest_id;
	m_game->m_client_list[client_h]->m_cur_quest_count = 0;
	m_game->m_client_list[client_h]->m_is_quest_completed = false;

	check_quest_environment(client_h);
	send_quest_contents(client_h);

	if (m_game->m_client_list[client_h]->m_quest > 0 && m_quest_config_list[m_game->m_client_list[client_h]->m_quest] != nullptr)
	{
		const int quest_remain = m_quest_config_list[m_game->m_client_list[client_h]->m_quest]->m_max_count - m_game->m_client_list[client_h]->m_cur_quest_count;
		m_game->send_notify_msg(0, client_h, Notify::QuestCounter, quest_remain, 0, 0, 0);
	}
}


void QuestManager::send_quest_contents(int client_h)
{
	int who, index, quest_type, contribution, target_type, target_count, iX, iY, range, quest_completed;
	char target_name[hb::shared::limits::NpcNameLen];

	if (m_game->m_client_list[client_h] == 0) return;

	index = m_game->m_client_list[client_h]->m_quest;
	if (index == 0) {
		m_game->send_notify_msg(0, client_h, Notify::QuestContents, 0, 0, 0, 0,
			0, 0, 0, 0, 0, 0, 0);
	}
	else {
		who = m_quest_config_list[index]->m_from;
		quest_type = m_quest_config_list[index]->m_type;
		contribution = m_quest_config_list[index]->m_contribution;
		target_type = m_quest_config_list[index]->m_target_config_id;
		target_count = m_quest_config_list[index]->m_max_count;
		iX = m_quest_config_list[index]->m_x;
		iY = m_quest_config_list[index]->m_y;
		range = m_quest_config_list[index]->m_range;
		std::memset(target_name, 0, sizeof(target_name));
		memcpy(target_name, m_quest_config_list[index]->m_target_name, hb::shared::limits::NpcNameLen - 1);
		quest_completed = (int)m_game->m_client_list[client_h]->m_is_quest_completed;

		m_game->send_notify_msg(0, client_h, Notify::QuestContents, who, quest_type, contribution, 0,
			target_type, target_count, iX, iY, range, quest_completed, target_name);
	}
}

void QuestManager::check_quest_environment(int client_h)
{
	int index;
	char target_name[hb::shared::limits::NpcNameLen];

	if (m_game->m_client_list[client_h] == 0) return;

	index = m_game->m_client_list[client_h]->m_quest;
	if (index == 0) return;
	if (m_quest_config_list[index] == 0) return;

	if (index >= 35 && index <= 40) {
		m_game->m_client_list[client_h]->m_quest = 0;
		m_game->m_client_list[client_h]->m_quest_id = 0;
		m_game->m_client_list[client_h]->m_quest_reward_amount = 0;
		m_game->m_client_list[client_h]->m_quest_reward_type = 0;
		m_game->send_notify_msg(0, client_h, Notify::QuestAborted, 0, 0, 0, 0);
		return;
	}

	if (m_quest_config_list[index]->m_quest_id != m_game->m_client_list[client_h]->m_quest_id) {
		m_game->m_client_list[client_h]->m_quest = 0;
		m_game->m_client_list[client_h]->m_quest_id = 0;
		m_game->m_client_list[client_h]->m_quest_reward_amount = 0;
		m_game->m_client_list[client_h]->m_quest_reward_type = 0;

		m_game->send_notify_msg(0, client_h, Notify::QuestAborted, 0, 0, 0, 0);
		return;
	}

	switch (m_quest_config_list[index]->m_type) {
	case squest::Type::MonsterHunt:
	case squest::Type::GoPlace:
		std::memset(target_name, 0, sizeof(target_name));
		memcpy(target_name, m_quest_config_list[index]->m_target_name, hb::shared::limits::NpcNameLen - 1);
		if (memcmp(m_game->m_map_list[m_game->m_client_list[client_h]->m_map_index]->m_name, target_name, 10) == 0)
			m_game->m_client_list[client_h]->m_quest_match_flag_loc = true;
		else m_game->m_client_list[client_h]->m_quest_match_flag_loc = false;
		break;
	}

}

bool QuestManager::check_is_quest_completed(int client_h)
{
	int quest_index;

	if (m_game->m_client_list[client_h] == 0) return false;
	if (m_game->m_client_list[client_h]->m_is_quest_completed) return false;
	quest_index = m_game->m_client_list[client_h]->m_quest;
	if (quest_index == 0) return false;

	if (m_quest_config_list[quest_index] != 0) {
		switch (m_quest_config_list[quest_index]->m_type) {
		case squest::Type::MonsterHunt:
			if ((m_game->m_client_list[client_h]->m_quest_match_flag_loc) &&
				(m_game->m_client_list[client_h]->m_cur_quest_count >= m_quest_config_list[quest_index]->m_max_count)) {
				m_game->m_client_list[client_h]->m_is_quest_completed = true;
				m_game->send_notify_msg(0, client_h, Notify::QuestCompleted, 0, 0, 0, 0);
				return true;
			}
			break;

		case squest::Type::GoPlace:
			if ((m_game->m_client_list[client_h]->m_quest_match_flag_loc) &&
				(m_game->m_client_list[client_h]->m_x >= m_quest_config_list[quest_index]->m_x - m_quest_config_list[quest_index]->m_range) &&
				(m_game->m_client_list[client_h]->m_x <= m_quest_config_list[quest_index]->m_x + m_quest_config_list[quest_index]->m_range) &&
				(m_game->m_client_list[client_h]->m_y >= m_quest_config_list[quest_index]->m_y - m_quest_config_list[quest_index]->m_range) &&
				(m_game->m_client_list[client_h]->m_y <= m_quest_config_list[quest_index]->m_y + m_quest_config_list[quest_index]->m_range)) {
				m_game->m_client_list[client_h]->m_is_quest_completed = true;
				m_game->send_notify_msg(0, client_h, Notify::QuestCompleted, 0, 0, 0, 0);
				return true;
			}
			break;
		}
	}

	return false;
}

void QuestManager::send_quest_prize(int client_h, bool is_given, uint8_t reward_kind, int item_id, int amount,
	int contribution_change)
{
	if (m_game->m_client_list[client_h] == nullptr) return;

	hb::net::PacketNotifyQuestPrize pkt{};
	pkt.header.msg_id = MsgId::Notify;
	pkt.header.msg_type = Notify::QuestReward;
	pkt.who = 4; // the city hall officer, the only quest giver that pays
	pkt.is_given = is_given ? 1 : 0;
	pkt.reward_kind = reward_kind;
	pkt.item_id = static_cast<int16_t>(item_id);
	pkt.amount = static_cast<int32_t>(amount);
	pkt.contribution = static_cast<int32_t>(m_game->m_client_list[client_h]->m_contribution);
	pkt.contribution_change = static_cast<int32_t>(contribution_change);
	m_game->m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

void QuestManager::clear_quest_status(int client_h)
{
	if (m_game->m_client_list[client_h] == 0) return;

	m_game->m_client_list[client_h]->m_quest = 0;
	m_game->m_client_list[client_h]->m_asked_quest = 0;
	m_game->m_client_list[client_h]->m_quest_id = 0;
	m_game->m_client_list[client_h]->m_quest_reward_type = 0;
	m_game->m_client_list[client_h]->m_quest_reward_amount = 0;
	m_game->m_client_list[client_h]->m_is_quest_completed = false;
}

void QuestManager::cancel_quest_handler(int client_h)
{
	if (m_game->m_client_list[client_h] == 0) return;

	clear_quest_status(client_h);
	m_game->send_notify_msg(0, client_h, Notify::QuestAborted, 0, 0, 0, 0);
}
