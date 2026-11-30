#include "game.h"
#include "screen_on_game.h"
#include "dialog_box_ids.h"
#include "dialog_box_npc_talk.h"
#include "lan_eng.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include <cstdio>
#include <cstring>
#include <format>
#include <string>

namespace NetworkMessageHandlers {

void handle_quest_counter(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_quest_manager().handle_quest_counter(data, msg_size);
}

void handle_quest_contents(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_quest_manager().handle_quest_contents(data, msg_size);
}

void handle_quest_reward(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_quest_manager().handle_quest_reward(data, msg_size);
}

void handle_quest_completed(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_quest_manager().handle_quest_completed(data, msg_size);
}

void handle_quest_aborted(CGame* game, char* data, uint32_t msg_size)
{
	auto* screen = game->get_active_screen_as<Screen_OnGame>();
	if (screen) screen->get_quest_manager().handle_quest_aborted(data, msg_size);
}

void npc_talk_handler(CGame* game, char* packet_data, uint32_t msg_size)
{
	std::string text;

	char reward_name[hb::shared::limits::ItemNameLen]{};
	char target_name[21]{};
	char temp[21]{};

	const auto* pkt = hb::net::PacketCast<hb::net::PacketNotifyNpcTalk>(packet_data, msg_size);
	if (!pkt) return;

	short npc_type = pkt->type;
	short response = pkt->response;
	int amount = pkt->amount;
	int contribution = pkt->contribution;
	int target_type = pkt->target_config_id;
	int target_count = pkt->target_count;
	int target_x = pkt->x;
	int target_y = pkt->y;
	int target_range = pkt->range;
	int question_type = 0;
	int index = 0;

	std::memset(reward_name, 0, sizeof(reward_name));
	memcpy(reward_name, pkt->reward_name, hb::shared::limits::ItemNameLen - 1);
	memcpy(target_name, pkt->target_name, 20);

	game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::NpcTalk, response, npc_type, 0);

	if ((npc_type >= 1) && (npc_type <= 100))
	{
		index = game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcTalk>(DialogBoxId::NpcTalk)->m_text_line_count;
		game->on_game()->m_msg_text_list2[index] = "  ";
		index++;
		question_type = 0;
		switch (npc_type) {
		case 1: //Monster Hunt
			std::snprintf(temp, hb::shared::limits::NpcNameLen, "%s", game->get_npc_config_name_by_id(target_type));
			text = std::format(NPC_TALK_HANDLER16, target_count, temp);
			game->on_game()->m_msg_text_list2[index] = text;
			index++;

			if (memcmp(target_name, "NONE", 4) == 0) {
				text = NPC_TALK_HANDLER17;//"
				game->on_game()->m_msg_text_list2[index] = text;
				index++;
			}
			else {
				std::memset(temp, 0, sizeof(temp));
				game->get_official_map_name(target_name, temp);
				text = std::format(NPC_TALK_HANDLER18, temp);//"Map : %s"
				game->on_game()->m_msg_text_list2[index] = text;
				index++;

				if (target_x != 0) {
					text = std::format(NPC_TALK_HANDLER19, target_x, target_y, target_range);//"Position: %d,%d within %d blocks"
					game->on_game()->m_msg_text_list2[index] = text;
					index++;
				}

				text = std::format(NPC_TALK_HANDLER20, contribution);//"
				game->on_game()->m_msg_text_list2[index] = text;
				index++;
			}
			question_type = 1;
			break;

		case 7: //
			game->on_game()->m_msg_text_list2[index] = NPC_TALK_HANDLER21;
			index++;

			if (memcmp(target_name, "NONE", 4) == 0) {
				text = NPC_TALK_HANDLER22;
				game->on_game()->m_msg_text_list2[index] = text;
				index++;
			}
			else {
				std::memset(temp, 0, sizeof(temp));
				game->get_official_map_name(target_name, temp);
				text = std::format(NPC_TALK_HANDLER23, temp);
				game->on_game()->m_msg_text_list2[index] = text;
				index++;

				if (target_x != 0) {
					text = std::format(NPC_TALK_HANDLER24, target_x, target_y, target_range);
					game->on_game()->m_msg_text_list2[index] = text;
					index++;
				}

				text = std::format(NPC_TALK_HANDLER25, contribution);
				game->on_game()->m_msg_text_list2[index] = text;
				index++;
			}
			question_type = 1;
			break;

		case hb::shared::owner::Slime: // Crusade
			game->on_game()->m_msg_text_list2[index] = NPC_TALK_HANDLER26;
			index++;

			text = NPC_TALK_HANDLER27;//"
			game->on_game()->m_msg_text_list2[index] = text;
			index++;

			text = NPC_TALK_HANDLER28;//"
			game->on_game()->m_msg_text_list2[index] = text;
			index++;

			text = NPC_TALK_HANDLER29;//"
			game->on_game()->m_msg_text_list2[index] = text;
			index++;

			text = NPC_TALK_HANDLER30;//"
			game->on_game()->m_msg_text_list2[index] = text;
			index++;

			text = " ";
			game->on_game()->m_msg_text_list2[index] = text;
			index++;

			if (memcmp(target_name, "NONE", 4) == 0) {
				text = NPC_TALK_HANDLER31;//"
				game->on_game()->m_msg_text_list2[index] = text;
				index++;
			}
			else {
				std::memset(temp, 0, sizeof(temp));
				game->get_official_map_name(target_name, temp);
				text = std::format(NPC_TALK_HANDLER32, temp);//"
				game->on_game()->m_msg_text_list2[index] = text;
				index++;
			}
			question_type = 2;
			break;
		}

		switch (question_type) {
		case 1:
			game->on_game()->m_msg_text_list2[index] = "  ";
			index++;
			game->on_game()->m_msg_text_list2[index] = NPC_TALK_HANDLER33;//"
			index++;
			game->on_game()->m_msg_text_list2[index] = NPC_TALK_HANDLER34;//"
			index++;
			game->on_game()->m_msg_text_list2[index] = "  ";
			index++;
			break;

		case 2:
			game->on_game()->m_msg_text_list2[index] = "  ";
			index++;
			game->on_game()->m_msg_text_list2[index] = NPC_TALK_HANDLER35;//"
			index++;
			game->on_game()->m_msg_text_list2[index] = "  ";
			index++;
			break;

		default: break;
		}
	}
}

} // namespace NetworkMessageHandlers
